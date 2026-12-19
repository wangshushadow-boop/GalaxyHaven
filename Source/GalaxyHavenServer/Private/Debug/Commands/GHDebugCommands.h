#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

#if !UE_BUILD_SHIPPING
class AGHPlanetCharacter;
class APlayerController;
struct FGHDebugBatch;
struct FGHDebugReply;

// 持有本连接开启的临时效果。普通状态修改（例如发物品）只提交一次，不在断开时逆向结算。
struct FGHDebugCommands
{
    FGHDebugReply Run(APlayerController& Operator, const FGHDebugBatch& Batch);
    void Close();
    bool OwnsClock(const UWorld* World) const;

private:
    struct FOverride
    {
        TWeakObjectPtr<AGHPlanetCharacter> Player;
        int32 Life = 0;
        bool bInvincible = false;
        bool bEndless = false;
        bool bFlight = false;
        bool bSprint = false;
    };
    TArray<FOverride> Effects;
    TWeakObjectPtr<UWorld> ClockWorld;
    bool bPaused = false;
    TOptional<float> PreviousScale;
    float CurrentScale = 1.f;
};
#endif
