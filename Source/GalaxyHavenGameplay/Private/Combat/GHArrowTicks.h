#pragma once

#include "Combat/GHArrowEffect.h"
#include "Algo/MinElement.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include <gametools/combat/periodic.hpp>

namespace GH::Archery
{
    inline int64 TimeMs(const UWorld& World)
    {
        return FMath::FloorToInt64(World.GetTimeSeconds() * 1000.);
    }

    // 专服只提交严格早于当前毫秒的跳点。这样同刻的到期和重新施加总在跳伤之前。
    template<class T>
    void Advance(TArray<T>& Active, int64 Now, const FGHArrowSource* Ending, auto&& Tick)
    {
        // 射手即将失效时，只推进受影响的目标。先按原顺序结清更早的各来源，再撤销本次会话。
        const auto Ends = [Ending](const T& S) { return Ending && S.Source == *Ending; };
        if (Ending && !Active.ContainsByPredicate(Ends)) return;
        for (;;)
        {
            Active.RemoveAll([Now](const T& S)
            {
                return !S.Source.Get() || (S.EndMs <= Now && S.NextMs >= S.EndMs);
            });
            // 稳定删除保留创建顺序，同刻按实例先后结算。多个来源按下一跳归并。
            const T* Earliest = Algo::MinElementBy(Active, [](const T& S) { return S.NextMs; });
            if (!Earliest || Earliest->NextMs >= Now) break;
            const int32 First = int32(Earliest - Active.GetData());
            const auto Due = gametools::combat::ticks_before(Earliest->StartMs, Earliest->EndMs,
                Earliest->Rules.IntervalMs, Earliest->NextMs, Now);
            if (!Due.valid || !Due.count)
            {
                Active.RemoveAt(First);
                continue;
            }
            const T Snapshot = *Earliest;
            // 每跳后重选。回调可能同步清空列表、移除其他来源或改变构件下标。
            Active[First].NextMs += Snapshot.Rules.IntervalMs;
            if (!Tick(Snapshot) && Active.IsValidIndex(First) && Active[First].Instance == Snapshot.Instance)
                Active.RemoveAt(First);
        }
        if (Ending) Active.RemoveAll(Ends);
    }

    template<class Owner, class T>
    void Schedule(Owner& Target, FTimerHandle& Timer, const TArray<T>& Active, void (Owner::*Wake)())
    {
        auto& World = *Target.GetWorld();
        auto& Manager = World.GetTimerManager();
        if (Active.IsEmpty())
        {
            Manager.ClearTimer(Timer);
            return;
        }
        int64 At = MAX_int64;
        for (const auto& S : Active) At = FMath::Min(At, FMath::Min(S.EndMs, S.NextMs + 1));
        const float Delay = float(FMath::Max<int64>(1, At - TimeMs(World))) * .001f;
        Manager.SetTimer(Timer, &Target, Wake, Delay, false);
    }
}
