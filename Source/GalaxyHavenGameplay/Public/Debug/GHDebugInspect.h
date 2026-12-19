#pragma once

#include "CoreMinimal.h"

class APlayerController;

namespace GH::Debug
{
    // 窗口订阅时按需拉取当前本地玩家。流量是整个连接的统计，非调参 RPC 专属。
    struct FSample
    {
        double Time = 0, Speed = 0, SpeedLimit = 0, PingMs = 0, FrameMs = 0, PeakErrorCm = 0;
        int32 Corrections = 0, MovementRevision = 0, Health = 0, Stamina = 0;
        int32 InBytesPerSecond = 0, OutBytesPerSecond = 0;
        int32 ActionSerial = 0, Life = 0;
        float Phase = 0;
        FVector Location = FVector::ZeroVector;
        FString Motion;
    };
    GALAXYHAVENGAMEPLAY_API FSample Sample(const APlayerController& Player);
}
