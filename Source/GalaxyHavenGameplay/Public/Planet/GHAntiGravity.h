#pragma once

#include "Action/GHActorIntent.h"
#include "Components/ActorComponent.h"
#include "Engine/TimerHandle.h"
#include "GHAntiGravity.generated.h"

UENUM()
enum class EGHGravityMode : uint8 { Idle, Powered, Charging };

// 只在开关和接地状态变化时同步。按专服时间计算续航，移动重放不扣电。
USTRUCT()
struct FGHGravityCell
{
    GENERATED_BODY()

    static constexpr double Capacity = 8.;
    UPROPERTY() EGHGravityMode Mode = EGHGravityMode::Idle;
    UPROPERTY() double ChangedAt = 0.;
    UPROPERTY() double Reserve = Capacity;
    UPROPERTY() uint32 Flight = 0;

    double Seconds(double Now) const
    {
        const double Elapsed = FMath::Max(0., Now - ChangedAt);
        if (Mode == EGHGravityMode::Powered) return FMath::Max(0., Reserve - Elapsed);
        if (Mode == EGHGravityMode::Charging) return FMath::Min(Capacity, Reserve + Elapsed * .5);
        return Reserve;
    }

    void Set(EGHGravityMode Next, double Now)
    {
        if (Mode == Next) return;
        Reserve = Seconds(Now);
        ChangedAt = Now;
        Mode = Next;
        if (Mode == EGHGravityMode::Powered) ++Flight;
    }
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHAntiGravity : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHAntiGravity();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    bool Active() const { return Cell.Mode == EGHGravityMode::Powered; }
    double SecondsLeft() const;
    uint64 EquippedPack() const;
    void Toggle();
    void Stop();

private:
    UPROPERTY(ReplicatedUsing=OnRep_Cell) FGHGravityCell Cell;
    UFUNCTION() void OnRep_Cell(const FGHGravityCell& Previous);
    UFUNCTION(Server, Reliable) void ServerSwitch(const FGHActionEpoch& Epoch, bool bEnable, uint32 Flight, uint64 Pack);
    UFUNCTION(Client, Reliable) void ClientNotice(const FGHActionEpoch& Epoch, const FText& Reason);
    void UpdatePower();
    FTimerHandle PowerTimer;
};
