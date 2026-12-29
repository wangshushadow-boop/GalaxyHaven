#include "Rewards/GHContribution.h"
#include <gametools/combat/contribution.hpp>

bool GH::Rewards::HasCredit(int32 Life, int32 CurrentLife, double At, double Until,
    EDeadline Deadline, double DistanceSqCm, double RangeSqCm)
{
    using Limit = gametools::combat::Deadline;
    return gametools::combat::qualifies_for_credit({Life, CurrentLife, At, Until, DistanceSqCm, RangeSqCm,
        Deadline == EDeadline::Inclusive ? Limit::Inclusive : Limit::Exclusive});
}
