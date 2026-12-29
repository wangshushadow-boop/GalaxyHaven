#pragma once

#include "Planet/GHEnvironment.h"
#include "Planet/GHPlanetFrame.h"

class AActor;
class UCapsuleComponent;
class UWorld;

namespace GH::Planet
{
    bool TreeHasGround(const UWorld& World, const AActor& Owner, const FTree& Tree);

    // 候选验收与正式场景使用相同的树干尺寸、阻挡通道和注册流程。
    struct FTrunk
    {
        FTrunk(const FPlanetFrame& Frame, const FTree& Tree);
        FBox Bounds() const;
        UCapsuleComponent* Install(AActor& Owner) const;

    private:
        FVector Center, Up;
        double Radius, HalfHeight;
    };
}
