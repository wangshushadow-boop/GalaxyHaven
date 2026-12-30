#pragma once

#include "CoreMinimal.h"
#include "GHWallet.generated.h"

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWallet
{
    GENERATED_BODY()
    UPROPERTY() int64 Balance = 0;
    UPROPERTY() int32 RentGoal = 0;
    // 只记录首次达成时的累计在线毫秒数。达标后再消费，不重置记录。
    UPROPERTY() int64 FirstIncomeMs = -1;
    UPROPERTY() int64 FirstSkillMs = -1;
    UPROPERTY() int64 FirstRentMs = -1;
    UPROPERTY(NotReplicated) int64 PlayedMs = 0;

    bool Valid() const
    {
        if (Balance < 0 || RentGoal <= 0 || PlayedMs < 0) return false;
        for (int64 Time : {FirstIncomeMs, FirstSkillMs, FirstRentMs})
            if (Time < -1 || Time > PlayedMs) return false;
        return true;
    }

    void Settle(int64 NextBalance, bool bHasSkill, int64 ElapsedMs)
    {
        if (FirstIncomeMs < 0 && NextBalance > Balance) FirstIncomeMs = ElapsedMs;
        if (FirstSkillMs < 0 && bHasSkill) FirstSkillMs = ElapsedMs;
        if (FirstRentMs < 0 && RentGoal > 0 && NextBalance >= RentGoal) FirstRentMs = ElapsedMs;
        Balance = NextBalance;
    }
};
