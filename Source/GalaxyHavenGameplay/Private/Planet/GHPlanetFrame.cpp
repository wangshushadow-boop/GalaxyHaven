#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetSpace.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include <gametools/planet/sphere.hpp>

namespace GH::Planet
{
    FPlanetFrame FrameFor(const UWorld* World)
    {
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return State ? State->Planet().Frame() : FPlanetFrame{};
    }

    TOptional<FVector> FPlanetFrame::TangentDelta(FVector FromCm, FVector TargetCm) const
    {
        if (FromCm.ContainsNaN() || TargetCm.ContainsNaN()) return {};
        const FVector OffsetM = ToLocal(FromCm);
        const double RadiusM = OffsetM.Size();
        const FVector Ray = UpAt(TargetCm);
        if (RadiusM <= UE_DOUBLE_SMALL_NUMBER * .01 || OffsetM.Dot(Ray) <= RadiusM * UE_DOUBLE_SMALL_NUMBER) return {};
        const auto HeightM = gametools::planet::tangent_height(ToPointM(Ray), ToPointM(OffsetM), RadiusM);
        if (!HeightM) return {};
        const FVector Delta = (Ray * (RadiusM + *HeightM) - OffsetM) * 100.;
        return Delta.IsNearlyZero(UE_DOUBLE_SMALL_NUMBER) ? FVector::ZeroVector : Delta;
    }
}
