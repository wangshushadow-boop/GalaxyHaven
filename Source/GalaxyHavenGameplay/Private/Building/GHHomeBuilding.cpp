#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "GameToolsSpace.h"
#include <gametools/building/placement.hpp>
#include <gametools/destruction/damage.hpp>
#include <gametools/destruction/stability.hpp>

namespace GH::Building
{
    EPlacement StrikePostJoint(FPiece& Post, const FPiece& Floor, uint8 Index)
    {
        namespace D = gametools::destruction;
        if (Index >= 2 || Post.JointDamageA > JointHealth || Post.JointDamageB > JointHealth)
            return EPlacement::Invalid;
        if (!Post.Fixed() || Post.Kind != EPart::Post) return EPlacement::NeedPost;
        if (!Floor.Fixed() || !Geometry::MatchesFoot(Post, Floor, false)) return EPlacement::Stale;
        if (Post.BrokenSupports.Contains(Floor.Id) || Post.JointDamage(Index) == JointHealth)
            return EPlacement::BrokenJoint;

        const D::TargetKey Key{D::TargetKind::Joint, PostJointId(Post, Floor, Index)};
        const D::Durability Target{Key, uint32(JointHealth - Post.JointDamage(Index)), JointHealth};
        const D::Hit Hit{Key, 50, 0};
        const auto Plan = D::plan_damage({&Target, 1}, {&Hit, 1});
        if (Plan.status != D::DamageStatus::Success || Plan.changes.size() != 1) return EPlacement::Invalid;
        uint8& Damage = Index == 0 ? Post.JointDamageA : Post.JointDamageB;
        Damage = uint8(JointHealth - Plan.changes.front().after);
        return EPlacement::Ready;
    }

    int32 NearestEdge(FVector Local)
    {
        // 与墙的 B1 选择一致。处在角上时优先编号较小的边。
        const double Distances[] = {Local.X, Local.Y, -Local.X, -Local.Y};
        int32 Edge = 0;
        for (int32 I = 1; I < 4; ++I)
            if (Distances[I] > Distances[Edge]) Edge = I;
        return Edge;
    }

    static gametools::building::LocalPoint FloorPoint(FVector Local)
    {
        Local.Z = 0;
        const auto P = GalaxyHaven::GameToolsSpace::ToGameToolsPosition(Local);
        return {P.x, P.y, P.z};
    }

    static uint64 SlotId(const FPiece& Piece)
    {
        return Geometry::SlotKey(Piece.FloorId, Piece.Level, Piece.Kind, Piece.Slot, Piece.Offset);
    }

    // 先确定用户指向的接点，再检查该姿态能否放置。占位、失稳和朝向错误都不切换到别处。
    static int32 PlacementSlot(EPart Kind, FVector Local, int32 Turns, int32 PreferredSlot)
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

    EPlacement PlanStructure(const TArray<FPiece>& Pieces, FVector Local, int32 Turns, FPiece& Out,
        int32 PreferredSlot, FLoadRules Rules)
    {
        namespace B = gametools::building;
        namespace D = gametools::destruction;
        if (Turns < 0 || Turns >= 24 || Out.Rotation >= 24 || Out.Level > 1 ||
            (Out.Kind != EPart::Decor && Out.Rotation % 6) ||
            ((Out.Kind == EPart::Wall || Out.Kind == EPart::Beam) && Out.Rotation % 12) ||
            (IsRoot(Out.Kind) && (Out.Level || Out.Rotation || Out.HostId)) ||
            ((IsDeck(Out.Kind) || Out.Kind == EPart::Stairs) && Out.Level) ||
            Out.Kind > EPart::Decor || Out.Kind == EPart::Block) return EPlacement::Invalid;
        Out.Slot = PlacementSlot(Out.Kind, Local, Turns, PreferredSlot);
        if (Out.Slot == INDEX_NONE) return EPlacement::Invalid;

        const bool bBase = IsRoot(Out.Kind);
        TArray<const FPiece*, TInlineAllocator<16>> Parts;
        std::vector<B::SlotId> Occupied;
        uint32 WallSlots = 0;
        int32 LastId = 0;
        for (const auto& P : Pieces)
        {
            LastId = FMath::Max(LastId, P.Id);
            if (!P.Fixed()) continue;
            if (bBase)
            {
                // 方形地基原地转九十度仍占同一位置，不能仅比较旋转后的变换。
                if (P.Kind == EPart::Foundation && Out.Kind == EPart::Foundation &&
                    FVector::DistSquared(P.Floor.GetLocation(),Out.Floor.GetLocation()) <= 1.)
                    return EPlacement::Occupied;
                if (IsRoot(P.Kind) && P.Floor.Equals(Out.Floor, .01)) return EPlacement::Occupied;
                continue;
            }
            if (P.FloorId != Out.FloorId || P.Kind == EPart::Block) continue;
            Parts.Add(&P);
            // 切成多片的墙各自受力，共用同一层的一个墙槽。
            if (P.Kind == EPart::Wall)
            {
                const uint32 Bit = 1u << (P.Level * 4 + P.Slot);
                if (WallSlots & Bit) continue;
                WallSlots |= Bit;
            }
            Occupied.push_back(SlotId(P));
        }
        if (LastId == MAX_int32) return EPlacement::Invalid;
        Out.Id = LastId + 1;
        if (bBase) Out.FloorId = Out.Id;
        if (Out.FloorId <= 0) return EPlacement::NeedFloor;

        const B::SlotId Slot = SlotId(Out);
        std::vector<B::Contact> Contacts;
        for (const auto* Lower : Parts)
        {
            if (!Lower->Supports(Out)) continue;
            const auto Type = uint32(Out.Kind);
            if (Out.Kind == EPart::Post)
            {
                if (!Geometry::MatchesFoot(Out, *Lower, true)) return EPlacement::NeedSupport;
                for (uint8 J = 0; J < 2; ++J)
                    Contacts.push_back({PostJointId(Out, *Lower, J), uint64(Lower->Id), Type, Type, true});
            }
            else Contacts.push_back({JointId(Out, *Lower), uint64(Lower->Id), Type, Type, true});
        }

        const auto Point = FloorPoint(Out.Floor.InverseTransformPosition(Out.Pose().GetLocation()));
        // 手选槽位与换位只在当前安装面生效。自动吸附仍受原三米半径约束。
        const bool bEdge = Out.Kind == EPart::Post || Out.Kind == EPart::Beam || Out.Kind == EPart::Wall;
        const auto Target = bEdge && PreferredSlot == INDEX_NONE ? FloorPoint(Geometry::Turn(Local,Turns)) : Point;
        const B::PlacementRequest Request{Target, 3., Out.Rotation, 24, bBase};
        const B::Candidate Choice{Slot, Point, Out.Rotation, {&Slot,1}, Contacts, bBase};
        const auto Placement = B::plan_placement(Request, {&Choice,1}, Occupied);
        if (Placement.status == B::PlacementStatus::Occupied) return EPlacement::Occupied;
        if (Placement.status == B::PlacementStatus::Unsupported) return EPlacement::NeedSupport;
        if (Placement.status == B::PlacementStatus::NoCandidate) return EPlacement::Miss;
        if (Placement.status != B::PlacementStatus::Success) return EPlacement::Invalid;

        // 试放也按 D3 单向传力。已建上层可能得到新支点，已断的柱脚不能重新参与。
        std::vector<D::StabilityNode> Nodes;
        std::vector<D::Anchor> Anchors;
        std::vector<D::StabilityEdge> Links;
        Parts.Add(&Out);
        Nodes.reserve(Parts.Num());
        Links.reserve(Parts.Num() * 2);
        for (const auto* Upper : Parts)
        {
            Nodes.push_back({uint64(Upper->Id)});
            if (IsRoot(Upper->Kind) && Upper->Contacts) Anchors.push_back({uint64(Upper->Id),0});
            for (const auto* Lower : Parts)
            {
                if (!Lower->Supports(*Upper)) continue;
                const auto Add = [&](uint64 Key)
                {
                    Links.push_back({Key, uint64(Upper->Id), uint64(Lower->Id), std::nullopt, 0});
                };
                if (Upper->Kind == EPart::Post)
                {
                    for (uint8 J = 0; J < 2; ++J)
                        if (Upper->JointDamage(J) < JointHealth) Add(PostJointId(*Upper, *Lower, J));
                }
                else Add(JointId(*Upper, *Lower));
            }
        }
        const auto Graph = D::analyze_stability(Nodes, Anchors, Links);
        if (Graph.status != D::StabilityStatus::Success) return EPlacement::Invalid;
        if (!Graph.detached_groups.empty()) return EPlacement::NeedSupport;
        return Failures(Pieces, Out.Floor, &Out, Rules).IsEmpty() ? EPlacement::Ready : EPlacement::Overload;
    }
}
