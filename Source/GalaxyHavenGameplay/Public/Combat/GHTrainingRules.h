#pragma once

#include "CoreMinimal.h"
#include "GHTrainingRules.generated.h"

USTRUCT()
struct FGHGuardRules
{
    GENERATED_BODY()

    UPROPERTY() int32 DurationMs = 600;
    UPROPERTY() int32 ParryMs = 100;
    UPROPERTY() double HalfAngle = 60.;
    UPROPERTY() int32 StaminaCost = 10;
    UPROPERTY() int32 ReductionBp = 5000;
    UPROPERTY() int32 InitialPoise = 6;
    UPROPERTY() int32 PoiseDamage = 6;

    bool Valid() const;
    bool Covers(FVector Up, FVector Forward, FVector Incoming) const;
};

USTRUCT()
struct FGHMultiHitRules
{
    GENERATED_BODY()

    UPROPERTY() int32 DurationMs = 300;
    UPROPERTY() int32 EvadeFromMs = 180;
    UPROPERTY() FIntPoint First = FIntPoint(100, 160);
    UPROPERTY() FIntPoint Second = FIntPoint(240, 280);
    UPROPERTY() int32 Power = 20;

    bool Valid() const;
};

// 只从服务端读取。练习动作启动时复制参数，调试改值从下一招生效。
UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API UGHTrainingRules : public UObject
{
    GENERATED_BODY()
public:
    static constexpr int32 BaseCounterPower = 12;
    static constexpr int32 BaseArmorDefense = 2;
    UPROPERTY(Config) int32 CounterPower = BaseCounterPower;
    UPROPERTY(Config) int32 ArmorDefense = BaseArmorDefense;
    UPROPERTY(Config) FGHGuardRules Guard;
    UPROPERTY(Config) FGHMultiHitRules MultiHit;

    static bool PracticeEnabled();
};

// 先复制当前练习服基线，再应用本世界的调试覆盖。进行中的动作独占这份快照。
struct FGHTrainingSnapshot
{
    FGHGuardRules Guard;
    FGHMultiHitRules MultiHit;
    int32 CounterPower;
    int32 ArmorDefense;
    explicit FGHTrainingSnapshot(const UWorld* World);
};

UENUM()
enum class EGHDefenseOutcome : uint8 { Inactive, Evaded, Parried, Blocked, GuardBroken, Hit };

// 最后一轮公开反馈，不复制个人体力、韧性或恢复计时。
USTRUCT()
struct FGHCounterReport
{
    GENERATED_BODY()

    UPROPERTY() int32 Volley = 0;
    UPROPERTY() int32 Serial = 0;
    UPROPERTY() int32 Applied = 0;
    UPROPERTY() EGHDefenseOutcome Outcome = EGHDefenseOutcome::Inactive;
    UPROPERTY() bool bStaggered = false;
    UPROPERTY() bool bDowned = false;
};
