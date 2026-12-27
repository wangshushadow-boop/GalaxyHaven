#pragma once

#include "CoreMinimal.h"
#include "Settings/GHRuleDefaults.h"
#include "GHTrainingRules.generated.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;

// 横扫和远射不要求预选目标，但只能命中出手时本营地的那一代训练兽。
struct FGHTrainingEncounter
{
    FGHTrainingEncounter() = default;
    explicit FGHTrainingEncounter(const AGHPlanetCharacter& Pawn);
    AGHTrainingBeast* Resolve(const AGHPlanetCharacter& Pawn) const;

private:
    TWeakObjectPtr<AGHTrainingBeast> Beast;
    int32 Generation = 0;
};

USTRUCT()
struct FGHGuardRules
{
    GENERATED_BODY()

    UPROPERTY() int32 DurationMs = GH::Defaults::GuardDurationMs;
    UPROPERTY() int32 ParryMs = GH::Defaults::ParryMs;
    UPROPERTY() int32 RiposteMs = GH::Defaults::RiposteMs;
    UPROPERTY() int32 RiposteBp = GH::Defaults::RiposteBp;
    UPROPERTY() double HalfAngle = GH::Defaults::GuardHalfAngle;
    UPROPERTY() int32 StaminaCost = GH::Defaults::GuardCost;
    UPROPERTY() int32 ReductionBp = GH::Defaults::GuardReductionBp;
    UPROPERTY() int32 InitialPoise = GH::Defaults::InitialPoise;
    UPROPERTY() int32 PoiseDamage = GH::Defaults::PoiseDamage;

    bool Valid() const;
    bool Covers(FVector Up, FVector Forward, FVector Incoming) const;
};

USTRUCT()
struct FGHMultiHitRules
{
    GENERATED_BODY()

    UPROPERTY() int32 DurationMs = GH::Defaults::MultiHitDurationMs;
    UPROPERTY() int32 EvadeFromMs = GH::Defaults::MultiHitEvadeMs;
    UPROPERTY() FIntPoint First = FIntPoint(GH::Defaults::FirstStartMs, GH::Defaults::FirstEndMs);
    UPROPERTY() FIntPoint Second = FIntPoint(GH::Defaults::SecondStartMs, GH::Defaults::SecondEndMs);
    UPROPERTY() int32 Power = GH::Defaults::Power;

    bool Valid() const;
};

// 只从服务端读取。练习动作启动时复制参数，调试改值从下一招生效。
UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API UGHTrainingRules : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) int32 ArmorDefense = GH::Defaults::ArmorDefense;
    UPROPERTY(Config) FGHGuardRules Guard;
    UPROPERTY(Config) FGHMultiHitRules MultiHit;

    static bool PracticeEnabled();
};

// 动作启动时复制当前世界生效值，反击力在预警时按怪物定义锁定。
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
