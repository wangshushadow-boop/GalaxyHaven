#include "Building/GHBuildSockets.h"
#include "Building/GHBuildGeometry.h"

namespace GH::Building
{
    int32 NearestEdge(FVector Local)
    {
        // 与墙的 B1 选择一致。处在角上时优先编号较小的边。
        const double Distances[] = {Local.X, Local.Y, -Local.X, -Local.Y};
        int32 Edge = 0;
        for (int32 I = 1; I < 4; ++I)
            if (Distances[I] > Distances[Edge]) Edge = I;
        return Edge;
    }

    // 先确定用户指向的接点，再检查该姿态能否放置。占位、失稳和朝向错误都不切换到别处。
    int32 Sockets::PlacementSlot(EPart Kind, FVector Local, int32 Turns, int32 PreferredSlot)
    {
        const bool bPost = Kind == EPart::Post;
        const bool bEdge = Kind == EPart::Wall || Kind == EPart::Beam;
        if (PreferredSlot != INDEX_NONE)
        {
            const int32 Count = bPost ? 8 : bEdge ? 4 : 0;
            return PreferredSlot >= 0 && PreferredSlot < Count ? PreferredSlot : INDEX_NONE;
        }
        if (!bPost) return bEdge ? (NearestEdge(Local) + Turns) % 4 : 0;

        // 瞄准边缘中央的柱座时选择边柱，其余区域仍可直接选择四角。
        const int32 Edge = NearestEdge(Local);
        if (FVector::DistSquared2D(Local, Geometry::Pin(Edge+4)) <= FMath::Square(Geometry::Inset * 2))
            return 4 + (Edge + Turns) % 4;
        int32 Corner = 0;
        double Best = DBL_MAX;
        for (int32 I = 0; I < 4; ++I)
        {
            const double D = FVector::DistSquared2D(Local, Geometry::Pin(I));
            if (D >= Best - .01) continue;
            Corner = I;
            Best = D;
        }
        return (Corner + Turns) % 4;
    }

    // 竖杆可以直接顶到常规板底。整块端面须落在板的实心区域，不能跨过梯口或钻孔。
    bool Sockets::RodSeat(const FPiece& Rod, const FPiece& Deck)
    {
        if (Rod.Kind != EPart::Module || !IsDeck(Deck.Kind) || Deck.LinkId ||
            Rod.FloorId != Deck.FloorId || !Rod.Floor.Equals(Deck.Floor,.01) ||
            (Rod.Spec.Shape != EGHShape::Rod1 && Rod.Spec.Shape != EGHShape::Rod2 &&
                Rod.Spec.Shape != EGHShape::Rod4)) return false;
        const auto Size = Rod.Extent();
        if (Rod.Drill.Edited())
        {
            if (!Rod.Drill.Connected() || !Rod.Drill.Boxes.ContainsByPredicate([&](const FBox& Box) {
                return Box.Max.Z >= Size.Z-.01 && Box.Min.X <= -Size.X+.01 &&
                    Box.Max.X >= Size.X-.01 && Box.Min.Y <= -Size.Y+.01 && Box.Max.Y >= Size.Y-.01;
            })) return false;
        }
        const double Top = Rod.LocalCm.Z + Size.Z;
        if (!FMath::IsNearlyEqual(Top, Deck.Level * Geometry::Storey + Geometry::PostHeight, .01))
            return false;
        const auto Center = Geometry::Turn(FVector(Rod.LocalCm.X, Rod.LocalCm.Y, 0.), 4 - Deck.Rotation/6);
        for (const auto& Box : Deck.CollisionBoxes())
        {
            const FVector Offset = (Box.Center-Center).GetAbs();
            if (Box.Center.Z - Box.Extent.Z <= -Geometry::PlateThickness / 2 + .01 &&
                Offset.X + Size.X <= Box.Extent.X + .01 && Offset.Y + Size.Y <= Box.Extent.Y + .01)
                return true;
        }
        return false;
    }

    // 从杆端的实际标高找楼板层。允许站在下方瞄准端部侧面，不能从杆身借用另一层的支点。
    EPlacement Sockets::SnapRodDeck(TConstArrayView<FPiece> Pieces, const FPiece& Rod, FVector Hit,
        int32 PreferredLevel, FPiece& Deck, FText* Hint)
    {
        if (!Rod.Fixed() || Rod.Kind != EPart::Module || !IsDeck(Deck.Kind)) return EPlacement::NeedFloor;
        const auto Offset = Rod.Pose().InverseTransformPosition(Hit);
        const auto Size = Rod.Extent();
        if (FMath::Abs(Offset.X) > Size.X+.01 || FMath::Abs(Offset.Y) > Size.Y+.01 ||
            Offset.Z > Size.Z+.01 || Offset.Z < Size.Z-Geometry::Inset-.01)
        {
            if (Hint) *Hint = INVTEXT("请瞄准竖杆顶端");
            return EPlacement::NeedSupport;
        }
        const int64 Height = int64(Rod.LocalCm.Z)+FMath::RoundToInt64(Size.Z)-int64(Geometry::PostHeight);
        const int32 Level = int32(Height/int64(StoreyCm));
        if (!ValidLevel(Deck.Kind,Level) || (PreferredLevel != AutoLevel && PreferredLevel != Level) ||
            Height % int64(StoreyCm))
        {
            if (Hint) *Hint = INVTEXT("竖杆顶端应高出楼面 3 米，可叠放 1 米和 2 米竖杆");
            return EPlacement::NeedSupport;
        }
        Deck.Floor = Rod.Floor;
        Deck.FloorId = Rod.FloorId;
        Deck.Level = Level;
        Deck.HostId = 0;
        if (Level)
        {
            const auto* Base = Pieces.FindByPredicate([&](const FPiece& P)
            {
                return P.Fixed() && P.FloorId == Rod.FloorId && !P.LinkId &&
                    P.Floor.Equals(Rod.Floor,.01) && ValidHost(Deck.Kind,Level,P.Kind,P.Level);
            });
            if (!Base) return EPlacement::NeedFloor;
            Deck.HostId = Base->Id;
        }
        if (RodSeat(Rod,Deck)) return EPlacement::Ready;
        if (Hint) *Hint = INVTEXT("需要完好的竖杆顶面，并避开梯口");
        return EPlacement::NeedSupport;
    }

    // 只有被明确选作桥板端点的柱头参与。相邻贴边的楼板和立柱不自动分载。
    bool Sockets::BridgeSeat(const FPiece& Post, const FPiece& Deck)
    {
        if (Post.Kind != EPart::Post || Deck.Kind != EPart::Deck || Deck.LinkId <= 0 ||
            Deck.Slot < 0 || Deck.Slot >= 4 || Post.Slot < 4 || Post.Slot >= 8) return false;
        const bool bFar = Post.FloorId != Deck.FloorId;
        if (bFar ? Post.Id != Deck.LinkId :
            (Post.Slot != Deck.Slot + 4 || Post.HostId != Deck.HostId || Post.Level != Deck.Level)) return false;
        const FVector Across = Deck.Floor.TransformVector(Geometry::Turn(FVector::ForwardVector, Deck.Slot));
        const FVector Outward = Post.Floor.TransformVector(Geometry::Turn(FVector::ForwardVector, Post.Slot));
        if (!Across.Equals(bFar ? -Outward : Outward, .00001) ||
            !Post.Floor.GetUnitAxis(EAxis::Z).Equals(Deck.Floor.GetUnitAxis(EAxis::Z), .00001)) return false;
        const auto Cap = Post.Pose().TransformPosition(FVector(0, 0, Geometry::PostHeight / 2));
        const auto Seat = Deck.Pose().TransformPosition(FVector(0, 0, -Geometry::PlateThickness / 2)) +
            Across * (bFar ? Geometry::Inset : -Geometry::Inset);
        return Cap.Equals(Seat, .01);
    }

    bool Sockets::SnapBridge(TConstArrayView<FPiece> Pieces, const FPiece& Start, FVector Hit, FPiece& Deck)
    {
        if (Start.Kind != EPart::Post || Start.Slot < 4 || Start.Slot >= 8 || Deck.Kind != EPart::Deck ||
            Start.FloorId != Deck.FloorId || Start.Level != Deck.Level) return false;
        const int32 Side = Start.Slot - 4;
        const FVector Local = Geometry::Turn(Start.Floor.InverseTransformPosition(Hit), 4 - Side);
        // 仅在中柱顶部外侧一半露出跨缝板，保留内侧安装常规楼板。
        if (Local.X < Geometry::Seat || Local.X > Geometry::Half + .01 ||
            FMath::Abs(Local.Y) > Geometry::Inset + .01 ||
            FMath::Abs(Local.Z - (Start.Level * Geometry::Storey + Geometry::PostHeight)) > Geometry::Inset) return false;
        FPiece Trial = Deck;
        Trial.Slot = Side;
        int32 Best = 0;
        for (const auto& Candidate : Pieces)
        {
            if (!Candidate.Fixed() || Candidate.Kind != EPart::Post || Candidate.FloorId == Deck.FloorId ||
                (Best && Candidate.Id >= Best)) continue;
            Trial.LinkId = Candidate.Id;
            if (BridgeSeat(Candidate, Trial)) Best = Candidate.Id;
        }
        if (!Best) return false;
        Deck.Slot = Side;
        Deck.LinkId = Best;
        return true;
    }
}
