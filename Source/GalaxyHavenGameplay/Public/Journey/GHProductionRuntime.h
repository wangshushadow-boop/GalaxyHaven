#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"

class UGHJourney;

// 一份工单只对应一个专服计时器。由所属会话负责在销毁前停止。
struct GALAXYHAVENGAMEPLAY_API FGHProductionRuntime
{
    void Commit(UGHJourney& Session, TOptional<float> RemainingSeconds = {});
    float Stop(UGHJourney& Session);
    void MillLost(UGHJourney& Session);

private:
    friend class FGHOrderLossTest;
    friend class FGHProductionPoseTest;
    void SetOperating(UGHJourney& Session, bool bRunning);
    void Finish(UGHJourney& Session);
    FTimerHandle Timer;
};
