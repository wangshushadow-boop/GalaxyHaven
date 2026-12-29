#pragma once

#include "Debug/GHParamId.h"
#include "GameFramework/Actor.h"
#include "Shared/GHResult.h"

class AGHPlanetCharacter;
class APawn;

namespace GH::Interaction
{
    enum class EVerb : uint8 { PickUp, OpenChest, StartWork, Collect };

    struct FReach
    {
        EGHParam Limit;
        double EyeHeight = 0.;
        double TargetHeight = 0.;
        bool bComplex = false;
    };

    // 一次查询只选择一种操作。目标由所属玩法提供，提示可缓存，执行时必须重新查询。
    struct GALAXYHAVENGAMEPLAY_API FOption
    {
        explicit FOption(EVerb InVerb) : Verb(InVerb) {}

        bool Consider(const AGHPlanetCharacter& Actor, AActor* Candidate, FReach Reach,
            TFunctionRef<EGHResult()> Check);
        EGHResult Status() const;
        bool Available() const { return Status() == EGHResult::Success; }
        template<class T> T* Selected() const { return Available() ? Cast<T>(Target.Get()) : nullptr; }

        EVerb Verb;
    private:
        TWeakObjectPtr<AActor> Target;
        EGHResult Result = EGHResult::NoTarget;
        double DistanceSquared = 0.;
    };

    GALAXYHAVENGAMEPLAY_API EGHResult CheckReach(const APawn& Actor, const AActor& Target, FReach Reach);
    GALAXYHAVENGAMEPLAY_API FText Failure(EVerb Verb, EGHResult Result);
}
