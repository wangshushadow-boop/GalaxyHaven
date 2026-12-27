#include "AI/GHWildCostRun.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"

namespace GH::WildCost
{
    static int64 Microseconds(uint64 Cycles)
    {
        return FMath::RoundToInt64(FPlatformTime::ToSeconds64(Cycles) * 1.e6);
    }

    static void WriteStep(const AI::FWildCostStep& S, int32 Index)
    {
        UE_LOG(LogTemp, Display,
            TEXT("WildCostStep step=%d advanceUs=%lld senseUs=%lld decisionUs=%lld pathUs=%lld ")
            TEXT("candidates=%d rays=%d spacing=%d sweeps=%d requests=%d pending=%d stale=%d ")
            TEXT("budget=%d expanded=%d invalidated=%d chasing=%d blocked=%d chaseRequests=%d chaseBlocked=%d"),
            Index, Microseconds(S.Advance), Microseconds(S.Sense), Microseconds(S.Decision), Microseconds(S.Path),
            S.Sight.Candidates, S.Sight.Rays, S.Spacing, S.Sweeps, S.Requests, S.Pending, S.Stale,
            S.Budget, S.Expanded, S.Invalidated, S.Chasing, S.Blocked, S.ChaseRequests, S.ChaseBlocked);
    }
}

bool GH::AI::FWildCostRun::Configure(bool bConflictingOptions)
{
    const TCHAR* Args = FCommandLine::Get();
    if (!FParse::Value(Args, TEXT("GHWildCostMode="), Mode)) return true;
    FParse::Value(Args, TEXT("GHWildCostCount="), Count);
    FParse::Value(Args, TEXT("GHWildCostSeed="), Seed);
    FParse::Value(Args, TEXT("GHWildCostWarmup="), Warmup);
    FParse::Value(Args, TEXT("GHWildCostSteps="), Steps);
    if ((Mode != TEXT("Patrol") && Mode != TEXT("Hunt") && Mode != TEXT("Blocked")) ||
        (Count != 10 && Count != 20 && Count != 64) || Seed <= 0 ||
        Warmup < 0 || Warmup > 3600 || Steps < 1 || Steps > 3600 ||
        bConflictingOptions)
    {
        UE_LOG(LogTemp, Error, TEXT("WildCost ERROR mode=%s count=%d step=0 reason=负载参数无效或混用了其他专服夹具、逐步跟踪"),
            *Mode, Count);
        Count = 0;
        return false;
    }
    Step = 0;
    Samples.Reset(Steps);
    const FString Platform = FPlatformProperties::PlatformName();
    UE_LOG(LogTemp, Display,
        TEXT("WildCostRun mode=%s count=%d seed=%d warmup=%d samples=%d build=%s-%s platform=%s"),
        *Mode, Count, Seed, Warmup, Steps, LexToString(FApp::GetBuildConfiguration()),
        LexToString(FApp::GetBuildTargetType()), *Platform);
    return true;
}

void GH::AI::FWildCostRun::WriteReport() const
{
    // 输出、分位排序和同条件对照都在测量窗之外，保留无查询的零值步。
    for (int32 I = 0; I < Samples.Num(); ++I)
        GH::WildCost::WriteStep(Samples[I], I + 1);
    UE_LOG(LogTemp, Display, TEXT("WildCost OK mode=%s count=%d seed=%d warmup=%d samples=%d"),
        *Mode, Count, Seed, Warmup, Steps);
}

void GH::AI::FWildCostRun::Reset(UWorld& World)
{
    if (FlushHandle.IsValid()) World.OnPostTickFlush().Remove(FlushHandle);
    for (const auto& Wall : Walls)
        if (Wall.IsValid()) Wall->DestroyComponent();
    *this = FWildCostRun{};
}
#endif
