#pragma once

#include "Production/GHProductionOrder.h"
#include "Engine/TimerHandle.h"

class UGHPlayerSession;

struct FGHLocalProduction
{
    TWeakObjectPtr<AGHFieldStation> Camp;
    TMap<int32, FGHPausedWork> Work;
    FGHProductionState Production;
    void Exchange(TWeakObjectPtr<AGHFieldStation>& Site, TMap<int32, FGHPausedWork>& Paused, FGHProductionState& State)
    {
        Swap(Camp, Site);
        Swap(Work, Paused);
        Swap(Production, State);
    }
};

// 仅专服持有。计时器只捕获工位及工单编号，不引用可变数组中的地址。
struct FGHProductionRuntime
{
private:
    friend class UGHPlayerSession;
    friend class FGHOrderLossTest;
    friend class FGHProductionPoseTest;
    TMap<int32, FTimerHandle> Timers;
    void Restore(UGHPlayerSession& Session, const TMap<int32, FGHPausedWork>& Saved);
    void Pause(UGHPlayerSession& Session, TMap<int32, FGHPausedWork>* Saved = nullptr);
    void Start(UGHPlayerSession& Session, FGHWorkplace& Place, TOptional<float> Remaining = {});
    void Lost(UGHPlayerSession& Session, FGHWorkplace& Place);
    void Stop(UGHPlayerSession& Session, FGHWorkplace& Place);
    void Finish(UGHPlayerSession& Session, int32 PlaceId, int32 OrderId);
    void SetOperating(UGHPlayerSession& Session, const FGHWorkplace& Place, bool bRunning);
};
