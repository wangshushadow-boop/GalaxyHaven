#include "Building/GHBuildGeometry.h"
#include "Building/GHBlockGeometry.h"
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
        if (Kind == EPart::Block) return Block::Boxes(Cells);
        if (!Cells.IsEmpty()) return Wall::Boxes(Cells);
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

        constexpr double Tread = (Landing - Entry) / Steps;
        constexpr double Rise = Storey / (Steps * 2);
        constexpr double Base = -Storey / 2;
        Result.Reserve(Steps * 2 + 1);
        for (int32 I = 0; I < Steps; ++I)
        {
            const double X = Entry + I * Tread;
            Box(X, X + Tread, -RunWidth, 0, Base, Base + (I + 1) * Rise);
            Box(X, X + Tread, 0, RunWidth, Base, -Base - I * Rise);
        }
        Box(Landing, Exit, -RunWidth, RunWidth, Base, 0);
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
        if (Kind == EPart::Block) return Floor;
        // 位置由槽确定。转角只改变朝向，不改变槽、柱脚身份或根地基。
        FVector P(0,0, Level * Storey + Extent().Z);
        if (Kind == EPart::Foundation) P.Z = -P.Z;
        if (Kind == EPart::Fence) P.Z -= FoundationDepth;
        if (Kind == EPart::Roof || IsDeck(Kind)) P.Z += PostHeight;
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
        if (Base.FloorId != Item.FloorId || !Base.Floor.Equals(Item.Floor,.01)) return false;
        if (Item.Level == 0)
        {
            if (Item.HostId || Base.Kind != EPart::Foundation || Base.Id != Base.FloorId) return false;
        }
        else if (Item.Level != 1 || !IsDeck(Base.Kind) || Base.Level || Item.HostId != Base.Id) return false;
        if (Item.Kind == EPart::Decor) return FitsDecor(Item.Offset, Item.Rotation, Base.Kind, Base.Rotation);
        return Item.Kind != EPart::Post || (Item.Slot >= 0 && Item.Slot < 8 && Item.Rotation < 24 && Item.Rotation % 6 == 0);
    }

    // 旧孔的接点号不变。每个座增加一对正交孔，按柱端 A、B 的局部位置配对。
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
