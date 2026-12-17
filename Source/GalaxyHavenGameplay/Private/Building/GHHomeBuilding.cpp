#include "Building/GHHomeBuilding.h"
#include "Engine/World.h"

namespace GH::Building
{
    static constexpr double Half = 200;
    static constexpr double Inset = 16;
    static constexpr double WallHeight = 260;
    static constexpr double BeamHeight = 30;
    static constexpr double Top = WallHeight + BeamHeight;

    FVector FPiece::Extent() const
    {
        switch (Kind)
        {
        case EPart::Foundation: return FVector(Half, Half, FoundationDepth / 2);
        case EPart::Post: return FVector(Inset, Inset, Top / 2);
        case EPart::Wall: return FVector(10, Half - 2 * Inset, WallHeight / 2);
        case EPart::Beam: return FVector(Inset, Half - 2 * Inset, BeamHeight / 2);
        case EPart::Roof: return FVector(Half, Half, 13);
        }
        return FVector::ZeroVector;
    }

    FTransform FPiece::Pose() const
    {
        const FQuat Turn(FVector::UpVector, Slot * UE_HALF_PI);
        FVector P(0,0,Extent().Z);
        if (Kind == EPart::Foundation) P.Z *= -1;
        if (Kind == EPart::Roof) P.Z += Top;
        if (Kind == EPart::Post) P.X = P.Y = Half - Inset;
        if (Kind == EPart::Wall || Kind == EPart::Beam) P.X = Half - Inset;
        if (Kind == EPart::Beam) P.Z += WallHeight;
        return FTransform(Floor.GetRotation() * Turn, Floor.TransformPosition(Turn.RotateVector(P)));
    }

    // 同一块地基的四个边位和四个角位逆时针编号。梁的两端对应同号和前一号角位。
    static int32 NearestSlot(FVector Local, bool bCorner)
    {
        if (bCorner) return Local.X >= 0 ? (Local.Y >= 0 ? 0 : 3) : (Local.Y >= 0 ? 1 : 2);
        if (FMath::Abs(Local.X) >= FMath::Abs(Local.Y)) return Local.X >= 0 ? 0 : 2;
        return Local.Y >= 0 ? 1 : 3;
    }

    static bool FitGround(const UWorld& World, FPiece& Piece, bool bSnap)
    {
        // 允许基座部分埋入岩土，中心和四角必须有地面，地板上方不能被岩土覆盖。
        const FVector Up = Piece.Floor.GetUnitAxis(EAxis::Z);
        constexpr double D = Half - 8;
        double Highest = -DBL_MAX, Lowest = DBL_MAX;
        constexpr double MaxDepth = 240;
        for (double X : {-D, 0., D})
        for (double Y : {-D, 0., D})
        {
            const FVector P = Piece.Floor.TransformPosition(FVector(X,Y,0));
            FHitResult Hit;
            if (!World.LineTraceSingleByObjectType(Hit, P + Up * MaxDepth, P - Up * MaxDepth,
                FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(HomeFooting), true)) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
                return false;
            const double H = (Hit.ImpactPoint - P).Dot(Up);
            Highest = FMath::Max(Highest, H);
            Lowest = FMath::Min(Lowest, H);
        }
        // 独立地基随最高落点抬升，拼接时保持地板齐平。
        const double Rise = bSnap ? 0 : Highest + 12;
        if (Highest > Rise || Rise - Lowest > MaxDepth) return false;
        Piece.FoundationDepth = FMath::Max(Piece.FoundationDepth, Rise - Lowest + 5);
        Piece.Floor.AddToTranslation(Up * Rise);
        return true;
    }

    EPlacement Plan(const UWorld& World, FVector Center, const TArray<FPiece>& Pieces,
        const FHitResult& Hit, EPart Kind, int32 Turns, FPiece& Out)
    {
        if (Kind > EPart::Roof || Turns < 0 || Turns >= 24) return EPlacement::Miss;
        Out = FPiece{};
        Out.Kind = Kind;
        if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
        {
            if (!Pieces.IsValidIndex(Box->PieceIndex) || !Pieces[Box->PieceIndex].Fixed() ||
                Pieces[Box->PieceIndex].Body.Get() != Box) return EPlacement::Miss;
            Out.Floor = Pieces[Box->PieceIndex].Floor;
            const FVector Local = Out.Floor.InverseTransformPosition(Hit.ImpactPoint);
            const int32 Side = (NearestSlot(Local, Kind == EPart::Post) + Turns) % 4;
            if (Kind == EPart::Foundation)
            {
                const FVector Offset = FQuat(FVector::UpVector, Side * UE_HALF_PI).RotateVector(FVector(2 * Half,0,0));
                Out.Floor.AddToTranslation(Out.Floor.TransformVector(Offset));
            }
            else if (Kind != EPart::Roof) Out.Slot = Side;
        }
        else
        {
            if (!Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EPlacement::Miss;
            if (Kind != EPart::Foundation) return EPlacement::NeedFloor;
            const FVector Up = (Hit.ImpactPoint - Center).GetSafeNormal();
            if (Up.IsNearlyZero() || Up.Dot(Hit.ImpactNormal) < .85) return EPlacement::Uneven;
            const auto North = FRotationMatrix::MakeFromZX(Up,
                FMath::Abs(Up.Z) < .99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
            Out.Floor = FTransform(FQuat(Up, Turns * UE_PI / 12) * North, Hit.ImpactPoint);
        }

        bool Supported = Kind == EPart::Foundation;
        for (const auto& Part : Pieces)
        {
            if (!Part.Fixed() || !Part.Floor.Equals(Out.Floor, .01)) continue;
            if (Part.Kind == Kind && Part.Slot == Out.Slot) return EPlacement::Occupied;
            if (Part.Supports(Out)) Supported = true;
        }
        if (!Supported) return EPlacement::NeedSupport;
        if (Kind == EPart::Foundation && !FitGround(World, Out, Hit.GetComponent()->IsA<UGHBuildingBox>()))
            return EPlacement::Uneven;

        // 相接的表面允许共面，内部不能占用角色、已有建筑或落石的空间。
        FCollisionObjectQueryParams Objects;
        Objects.AddObjectTypesToQuery(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        if (Kind != EPart::Foundation) Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        const auto Pose = Out.Pose();
        if (World.OverlapAnyTestByObjectType(Pose.GetLocation(), Pose.GetRotation(), Objects,
            FCollisionShape::MakeBox(Out.Extent() - FVector(.5)))) return EPlacement::Occupied;
        if (Kind != EPart::Foundation && !Failures(Pieces, Out.Floor, &Out).IsEmpty())
            return EPlacement::Overload;
        return EPlacement::Ready;
    }
}
