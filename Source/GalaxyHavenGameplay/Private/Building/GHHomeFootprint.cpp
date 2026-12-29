#include "Building/GHHomeFootprint.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModuleGround.h"
#include "Engine/World.h"
#include "Planet/GHHomeScene.h"

namespace GH::Building
{
    bool CheckHomeFootprint(const UWorld& World, FVector SiteM)
    {
        if (SiteM.ContainsNaN() || SiteM.IsNearlyZero()) return false;
        const auto Coordinates = Planet::FrameFor(&World);
        const FVector Center = Coordinates.ToWorld(SiteM);
        // 地图验收沿用固定采样方向，不随玩家建造的朝向基准改变。
        const auto SiteFrame = [&](FVector Point)
        {
            const auto Radial = Coordinates.UpAt(Point);
            return FRotationMatrix::MakeFromZX(Radial,
                FMath::Abs(Radial.Z) < .99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
        };
        const FQuat Frame = SiteFrame(Center);
        const FVector Up = Frame.GetAxisZ();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeFootprint), true);
        TArray<FPiece> Beams;

        // 按一米间距检查 6 × 6 米空地。以同一切平面量高差，避免把球面误当作平地。
        for (int32 Y = -3; Y <= 3; ++Y)
        for (int32 X = -3; X <= 3; ++X)
        {
            const FVector Site = Center + Frame.RotateVector(FVector(X, Y, 0) * 100.);
            FHitResult Hit;
            if (!World.LineTraceSingleByChannel(Hit, Site + Up * 250., Site - Up * 100., ECC_Visibility, Query) ||
                !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) ||
                Hit.ImpactNormal.Dot(Up) < .98 || FMath::Abs((Hit.ImpactPoint - Site).Dot(Up)) > 5.) return false;

            // 在中线和两侧试铺三根横放的两米木方。只对副本检查接地、占位和承载。
            if (X != 0 || Y % 2 != 0) continue;
            FPiece Beam;
            Beam.Id = Beams.Num() + 1;
            Beam.Kind = EPart::Module;
            Beam.Spec.Shape = EGHShape::Rod2;
            Beam.Spec.Material = Block::Wood;
            constexpr int32 AlongX = 8;
            if (Module::Ground(Hit, AlongX, Beam, SiteFrame(Hit.ImpactPoint)) != EPlacement::Ready) return false;
            Module::AlignGround(Beams, Beam, &Hit);
            if (Validation::CheckSpace(World, Beams, Beam, {}) != EPlacement::Ready || !Beam.Anchored()) return false;
            Beams.Add(MoveTemp(Beam));
        }
        int32 Rejected = 0;
        return Validation::CheckBatch({}, Beams, {}, Rejected) == EPlacement::Ready;
    }
}
