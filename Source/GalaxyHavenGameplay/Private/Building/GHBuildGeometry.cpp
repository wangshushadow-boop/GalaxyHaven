#include "Building/GHBuildGeometry.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBlockGeometry.h"
#include "Building/GHPartShape.h"
#include <gametools/building/snap.hpp>

namespace GH::Building
{
    bool FPiece::Owns(const UGHBuildingBox* Box) const
    {
        return Box && Body.IsValid() && (Box == Body.Get() || Box->GetAttachParent() == Body.Get());
    }

    FVector FPiece::Footing(int32 Index) const
    {
        using namespace Geometry;
        if (GroundModule()) return Module::Footing(*this,Index);
        const double X = Kind == EPart::Fence ? FenceHalf - 8 : Half - 8;
        const double Y = Kind == EPart::Fence ? FenceWidth / 2 - 2 : Half - 8;
        return FVector((Index/3-1)*X, (Index%3-1)*Y, 0.);
    }

    TArray<Wall::FBoxPart> FPiece::CollisionBoxes() const
    {
        using namespace Geometry;
        if (Drill.Edited())
        {
            TArray<Wall::FBoxPart> Remainder;
            Remainder.Reserve(Drill.Boxes.Num());
            for (const FBox& Box : Drill.Boxes)
                Remainder.Add(Wall::FBoxPart{Box.GetCenter(),Box.GetExtent()});
            return Remainder;
        }
        if (Kind == EPart::Module) return Module::Boxes(*this);
        if (Kind == EPart::Block) return Block::Boxes(Cells);
        if (Kind == EPart::Wall) return Wall::Boxes(Cells, WallCover);
        if (Kind != EPart::Stairs && Kind != EPart::StairDeck) return {{FVector::ZeroVector, Extent()}};

        // 开口由四条边框围成。阶梯和平台与洞口完全共边，每跑单独占用半幅。
        TArray<Wall::FBoxPart> Result;
        const auto Box = [&](double X0, double X1, double Y0, double Y1, double Z0, double Z1)
        {
            const FVector Min(X0,Y0,Z0), Max(X1,Y1,Z1);
            Result.Add(Wall::FBoxPart{(Max + Min)/2, (Max - Min)/2});
        };
        if (Kind == EPart::StairDeck)
        {
            constexpr double Z = PlateThickness / 2;
            Box(-Half, Entry, -Half, Half, -Z, Z);
            Box(Exit, Half, -Half, Half, -Z, Z);
            Box(Entry, Exit, -Half, -RunWidth, -Z, Z);
            Box(Entry, Exit, RunWidth, Half, -Z, Z);
            return Result;
        }

        // 两级厚的梯段让相邻踏面咬合，同时给下层同向梯留下完整净空。
        constexpr double Thickness = 2 * Rise;
        constexpr double Base = -Storey / 2;
        Result.Reserve(Steps * 2 + 1);
        for (int32 I = 0; I < Steps; ++I)
        {
            const double X = Entry + I * Tread;
            const double Up = Base + (I + 1) * Rise;
            const double Back = -Base - I * Rise;
            Box(X, X + Tread, -RunWidth, 0, FMath::Max(Base, Up - Thickness), Up);
            Box(X, X + Tread, 0, RunWidth, Back - Thickness, Back);
        }
        Box(Landing, Exit, -RunWidth, RunWidth, -Thickness, 0);
        if (bLeftStairs)
            for (auto& Step : Result) Step.Center.Y *= -1.;
        return Result;
    }

    FVector FPiece::Extent() const
    {
        using namespace Geometry;
        switch (Kind)
        {
        case EPart::Foundation: return FVector(Half, Half, FoundationDepth / 2);
        case EPart::Post: return FVector(Inset, Inset, PostHeight / 2);
        case EPart::Wall: return FVector(Wall::Thickness/2, Half, WallHeight / 2);
        case EPart::Beam: return FVector(Inset, Half - 2 * Inset, BeamHeight / 2);
        case EPart::Block: return FVector::ZeroVector;
        case EPart::Module: return Module::Extent(*this);
        case EPart::Deck:
        case EPart::StairDeck:
        case EPart::Roof: return FVector(Half, Half, PlateThickness / 2);
        case EPart::Stairs: return FVector(FMath::Max(-Entry, Exit), RunWidth, Storey / 2);
        case EPart::Fence: return FVector(FenceHalf, FenceWidth / 2, (FenceHeight + FoundationDepth) / 2);
        case EPart::Decor: return FVector(DecorHalf);
        }
        return FVector::ZeroVector;
    }

    FTransform FPiece::Pose() const
    {
        using namespace Geometry;
        if (Kind == EPart::Module) return Module::Pose(*this);
        if (Kind == EPart::Block) return Floor;
        // 位置由槽确定。转角只改变朝向，不改变槽、柱脚身份或根地基。
        FVector P(0,0, Level * Storey + Extent().Z);
        if (Kind == EPart::Foundation) P.Z = -P.Z;
        if (Kind == EPart::Fence) P.Z -= FoundationDepth;
        if (Kind == EPart::Roof || IsDeck(Kind)) P.Z += PostHeight;
        if (Kind == EPart::Deck && LinkId) P += Turn(FVector(Half,0.,0.), Slot);
        if (Kind == EPart::Post) P += Pin(Slot);
        if (Kind == EPart::Wall) P += WallPin(Slot);
        if (Kind == EPart::Beam) P += Pin(4 + Slot);
        if (Kind == EPart::Beam) P.Z += WallHeight;
        if (Kind == EPart::Decor) P += FVector(Offset.X,Offset.Y,0.);
        const FQuat Facing(FVector::UpVector, (Slot % 4) * UE_HALF_PI + Rotation * UE_PI / 12);
        return FTransform(Floor.GetRotation() * Facing, Floor.TransformPosition(P));
    }
}

namespace GH::Building::Geometry
{
    bool SetGrid(FPiece& Root, const FPiece& Anchor, FIntPoint Step)
    {
        if (Root.Kind != EPart::Foundation || Anchor.Kind != EPart::Foundation) return false;
        const int64 X = int64(Anchor.GridCell.X) + Step.X;
        const int64 Y = int64(Anchor.GridCell.Y) + Step.Y;
        if (X < MIN_int32 || X > MAX_int32 || Y < MIN_int32 || Y > MAX_int32) return false;
        // 基准存于每块地基上，首块消失后仍然从同一原点重算。首块的 Floor 也适用于独立新放和试算。
        const FTransform Origin = Anchor.GridCell == FIntPoint::ZeroValue ? Anchor.Floor : Anchor.GridOrigin;
        Root.GridOrigin = Origin;
        Root.GridCell = FIntPoint(int32(X), int32(Y));
        Root.Floor = FTransform(Origin.GetRotation(), Origin.TransformPosition(FVector(X * (2*Half),Y * (2*Half),0.)));
        return true;
    }

    // 自由组合的单级只占自身进深，横向保留一个角色宽度，转向平台在两轴上均留出转身空间。
    // 与旁边一级共享的竖直边界可接触。未把踏步当作模板的玩家也能独立检查上方净空。
    static bool ClearTread(const FPiece& StepPart, const FPiece& Other)
    {
        if (StepPart.Kind != EPart::Module ||
            (StepPart.Spec.Shape != EGHShape::Step && StepPart.Spec.Shape != EGHShape::Landing)) return true;
        const auto Size = StepPart.Extent();
        const double HalfX = FMath::Min(Size.X,36.);
        const auto Relative = Other.Pose().GetRelativeTransform(StepPart.Pose());
        for (const auto& Box : Other.CollisionBoxes())
        {
            const auto Bounds = FBox::BuildAABB(Box.Center,Box.Extent).TransformBy(Relative);
            if (Bounds.Max.Z > Size.Z+.01 && Bounds.Min.Z < Size.Z+182. &&
                Bounds.Max.X > -HalfX+.01 && Bounds.Min.X < HalfX-.01 &&
                Bounds.Max.Y > -36. && Bounds.Min.Y < 36.) return false;
        }
        return true;
    }

    // 以两跑中心线和转向平台校验真实通道。与放置顺序无关，摆件和外伸墙格也检查实体盒。
    bool StairClearance(const FPiece& A, const FPiece& B, FText* Hint)
    {
        if (!ClearTread(A,B) || !ClearTread(B,A))
        {
            if (Hint) *Hint = INVTEXT("踏步或转角平台净空不足");
            return false;
        }
        if (A.Kind != EPart::Stairs && B.Kind != EPart::Stairs) return true;
        const FPiece& Stair = A.Kind == EPart::Stairs ? A : B;
        const FPiece& Other = A.Kind == EPart::Stairs ? B : A;
        if (Other.FloorId != Stair.FloorId && Other.Kind != EPart::Module && !Other.LinkId) return true;
        const auto Reject = [&](const TCHAR* Reason)
        {
            if (Hint) *Hint = FText::FromString(FString::Printf(TEXT("第 %d 层楼梯%s"),Stair.Level+1,Reason));
            return false;
        };
        if (Other.Kind == EPart::Stairs)
        {
            if (FMath::Abs(int32(Other.Level) - Stair.Level) != 1) return true;
            // 同格叠放须共用转向平台一侧，避免上一段出口落在下一段的梯底。
            return (Stair.Rotation == Other.Rotation && Stair.bLeftStairs == Other.bLeftStairs) ||
                Reject(TEXT("转向不匹配，请对齐上下两段的朝向和左右侧"));
        }
        if (Other.Id == Stair.HostId && Other.Kind == EPart::StairDeck) return true;
        if (Other.Kind != EPart::Block && Other.Kind != EPart::Module && !Other.LinkId &&
            (Other.Level + 1 < Stair.Level || Other.Level > Stair.Level + 1)) return true;
        if (Other.Kind == EPart::StairDeck && Other.Level + 1 == Stair.Level &&
            Other.Rotation != Stair.Rotation) return Reject(TEXT("入口与下方梯口错向"));

        constexpr double Radius = 36., Height = 182.;
        constexpr double Approach = (Entry - Half + Wall::Thickness) / 2;
        constexpr double Platform = (Landing + Exit) / 2;
        const double Lane = (Stair.bLeftStairs ? 1. : -1.) * RunWidth / 2;
        const FTransform Relative = Other.Pose().GetRelativeTransform(Stair.Pose());
        for (const auto& Box : Other.CollisionBoxes())
        {
            const FBox Bounds = FBox::BuildAABB(Box.Center,Box.Extent).TransformBy(Relative);
            if (Bounds.Max.Z <= -Storey/2 + .01 || Bounds.Min.Z >= Storey/2 + Height ||
                Bounds.Min.Y >= RunWidth || Bounds.Max.Y <= -RunWidth) continue;
            const auto Blocked = [&](double X0, double X1, double Y0, double Y1, double Z)
            {
                const double FloorZ = Z - Storey/2;
                return Bounds.Max.X > X0 - Radius && Bounds.Min.X < X1 + Radius &&
                    Bounds.Max.Y > Y0 - Radius && Bounds.Min.Y < Y1 + Radius &&
                    Bounds.Max.Z > FloorZ + .01 && Bounds.Min.Z < FloorZ + Height;
            };
            if (Blocked(Approach,Entry,Lane,Lane,0.)) return Reject(TEXT("入口受阻"));
            if (Blocked(Approach,Entry,-Lane,-Lane,Storey)) return Reject(TEXT("出口受阻"));
            if (Blocked(Platform,Platform,-RunWidth/2,RunWidth/2,Storey/2)) return Reject(TEXT("转向平台受阻"));
            for (int32 I = 0; I < Steps; ++I)
            {
                const double X = Entry + Tread * I;
                const double End = I == Steps - 1 ? Platform : X + Tread;
                if (Blocked(X,End,Lane,Lane,(I+1)*Rise) ||
                    Blocked(X,End,-Lane,-Lane,Storey - I*Rise)) return Reject(TEXT("梯段净空不足"));
            }
        }
        return true;
    }

    // 将四分之一圈的楼板开口转回模板坐标，再对照双方面内的四条分离轴。
    bool FitsDecor(FIntPoint Offset, uint8 Rotation, EPart BaseKind, uint8 BaseRotation)
    {
        const auto P = Turn(FVector(Offset.X,Offset.Y,0), 4 - BaseRotation/6);
        const double Angle = (int32(Rotation) - BaseRotation) * UE_PI / 12;
        const double C = FMath::Cos(Angle), S = FMath::Sin(Angle);
        const double Bounds = DecorHalf * (FMath::Abs(C) + FMath::Abs(S));
        if (FMath::Max(FMath::Abs(P.X), FMath::Abs(P.Y)) + Bounds > Half + UE_KINDA_SMALL_NUMBER) return false;
        if (BaseKind != EPart::StairDeck) return true;
        const double X = P.X - (Entry + Exit)/2;
        constexpr double RX = (Exit - Entry)/2;
        return FMath::Abs(X) >= RX + Bounds || FMath::Abs(P.Y) >= RunWidth + Bounds ||
            FMath::Abs(C*X + S*P.Y) >= RX*FMath::Abs(C) + RunWidth*FMath::Abs(S) + DecorHalf ||
            FMath::Abs(C*P.Y - S*X) >= RX*FMath::Abs(S) + RunWidth*FMath::Abs(C) + DecorHalf;
    }

    bool OnSurface(const FPiece& Item, const FPiece& Base)
    {
        if (Base.FloorId != Item.FloorId || Base.LinkId || !Base.Floor.Equals(Item.Floor,.01)) return false;
        if (Item.Level == 0)
        {
            if (Item.HostId || Base.Kind != EPart::Foundation || Base.Id != Base.FloorId) return false;
        }
        else if (!ValidLevel(Item.Kind,Item.Level) || !ValidHost(Item.Kind,Item.Level,Base.Kind,Base.Level) ||
            Item.HostId != Base.Id) return false;
        if (Item.Kind == EPart::Decor) return FitsDecor(Item.Offset, Item.Rotation, Base.Kind, Base.Rotation);
        return Item.Kind != EPart::Post || (Item.Slot >= 0 && Item.Slot < 8 && Item.Rotation < 24 && Item.Rotation % 6 == 0);
    }

    bool FootIntact(const FPiece& Post, const FPiece& Base, uint8 Index)
    {
        if (Post.JointDamage(Index) >= JointHealth) return false;
        if (!Post.Drill.Edited() && !Base.Drill.Edited()) return true;
        const FVector Local(Index ? PostJointOffset : -PostJointOffset,0.,-PostHeight/2);
        const auto Contains = [](const FGHDrillShape& Shape, FVector PinPoint)
        {
            return !Shape.Edited() || Shape.Boxes.ContainsByPredicate([&](const FBox& Box) {
                return Box.ExpandBy(.01).IsInside(PinPoint);
            });
        };
        return Contains(Post.Drill,Local) &&
            Contains(Base.Drill,Base.Pose().InverseTransformPosition(Post.Pose().TransformPosition(Local)));
    }

    // 每个座有两对正交孔，按柱端 A、B 的局部位置配对。
    bool MatchesFoot(const FPiece& Post, const FPiece& Base, bool bGenerate)
    {
        namespace B = gametools::building;
        if (Post.Id <= 0 || Base.Id <= 0 || !OnSurface(Post,Base)) return false;
        const auto Grid = [](FVector V) -> B::GridPoint
        {
            return {FMath::RoundToInt64(V.X), FMath::RoundToInt64(V.Y), FMath::RoundToInt64(V.Z)};
        };
        constexpr uint32 Type = uint32(EPart::Post);
        const FVector Origin = Pin(Post.Slot) + FVector(0,0,Post.Level*Storey);
        B::Socket Feet[2], Seats[4];
        for (uint64 I = 0; I < 2; ++I)
        {
            const FVector Offset(I == 0 ? -PostJointOffset : PostJointOffset, 0, 0);
            const FVector Foot = Turn(Offset, Post.Slot + Post.Rotation/6);
            Feet[I] = {{uint64(Post.Id), I}, Grid(bGenerate ? Foot : Origin + Foot), Type, -3};
            const uint64 First = uint64(Post.Slot) * 2 + I;
            Seats[I] = {{uint64(Base.Id), First}, Grid(Origin + Turn(Offset,Post.Slot)), Type, 3};
            Seats[I+2] = {{uint64(Base.Id), First + 16}, Grid(Origin + Turn(Offset,Post.Slot + 1)), Type, 3};
        }
        if (bGenerate)
        {
            const B::OrientedTemplate Template{Type, Post.Rotation, Feet};
            const auto Poses = B::generate_poses({&Template,1}, Seats);
            if (Poses.status != B::SocketStatus::Success) return false;
            for (const auto& Pose : Poses.poses)
                if (Pose.origin == Grid(Origin) && Pose.pairs.size() == 2) return true;
            return false;
        }
        const auto Match = B::match_sockets(Feet, Seats);
        return Match.status == B::SocketStatus::Success && Match.pairs.size() == 2;
    }
}
