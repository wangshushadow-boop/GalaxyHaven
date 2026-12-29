#pragma once

#include "CoreMinimal.h"

namespace GH::Rewards
{
    enum class EDeadline : uint8 { Exclusive, Inclusive };
    GALAXYHAVENGAMEPLAY_API bool HasCredit(int32 Life, int32 CurrentLife, double At, double Until,
        EDeadline Deadline, double DistanceSqCm = 0., double RangeSqCm = 0.);
}
