#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"

class AGHFieldStation;
class UGHPlayerSession;

// 一份工单只对应一个专服计时器。由所属会话负责在销毁前停止。
struct GALAXYHAVENGAMEPLAY_API FGHProductionRuntime
{
    void Restore(UGHPlayerSession& Session, TWeakObjectPtr<AGHFieldStation> SavedMill, float RemainingSeconds);
    void Commit(UGHPlayerSession& Session, TOptional<float> RemainingSeconds = {});
    float Stop(UGHPlayerSession& Session);
    static void OnFacilityRemoved(UGHPlayerSession& Session, const AGHFieldStation& Station);

private:
    friend class FGHOrderLossTest;
    friend class FGHProductionPoseTest;
    void SetOperating(UGHPlayerSession& Session, bool bRunning);
    void MillLost(UGHPlayerSession& Session);
    void Finish(UGHPlayerSession& Session);
    FTimerHandle Timer;
};
