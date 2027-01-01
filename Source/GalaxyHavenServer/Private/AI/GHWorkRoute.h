#pragma once

#include "CoreMinimal.h"

class AGHFieldStation;
class AGHPlanetCharacter;

namespace GH::AI
{
    // 营地最后几米的路线。只给角色提供目标，不写入角色位置或生产状态。
    struct FWorkRoute
    {
        enum class EStep { Moving, Arrived, Blocked };
        AGHPlanetCharacter* Spawn(AGHFieldStation& Station);
        EStep Advance(AGHPlanetCharacter& Worker, float Delta);
        void ReturnHome();
        FVector Goal = FVector::ZeroVector;
#if WITH_DEV_AUTOMATION_TESTS
        int32 Probes = 0, Replans = 0;
#endif

    private:
        FVector Origin = FVector::ZeroVector;
        TOptional<FVector> Turn;
        bool bPastTurn = false;
        bool bRetried = false;
        float Stalled = 0.f;
        double BestDistance = TNumericLimits<double>::Max();

        TOptional<FVector> Probe(const UWorld& World, FVector From, const AGHPlanetCharacter* Walker);
    };
}
