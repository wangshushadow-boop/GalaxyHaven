#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/GHTrainingRules.h"
#include "Combat/GHMeleeContact.h"
#include "Settings/GHRuleDefaults.h"
#include "GHActions.generated.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGHBeast;
class UGHJourney;
class UGHDebugTuning;
struct FGHSkillDefinition;
enum class EGHParam : uint16;
enum class EGHAction : uint8;

namespace GH::Melee
{
    constexpr int64 LightMs = Defaults::LightMs, HeavyMs = Defaults::HeavyMs;
    constexpr int64 FullMs = Defaults::FullMs, TimeoutMs = Defaults::TimeoutMs;
    constexpr int64 BufferMs = Defaults::BufferMs;
    constexpr uint8 SwordSteps = 4;
    constexpr uint8 LightSteps(bool bSword) { return bSword ? SwordSteps : 3; }
    enum class EStage : uint8 { Tap, Light, Heavy, Full };

    void SetBaselines(UGHDebugTuning& Store);
    FString Validate(TConstArrayView<double> Values, EGHParam First, UWorld* World);

    constexpr EStage StageAt(int64 Age, int64 Light, int64 Heavy, int64 Full)
    {
        return Age < Light ? EStage::Tap : Age < Heavy ? EStage::Light :
               Age < Full ? EStage::Heavy : EStage::Full;
    }

    constexpr int32 PowerAt(int64 Age, int64 Full, int32 Base, int32 Step)
    {
        return Base + int32(FMath::Clamp<int64>(Age, 0, Full) / Step);
    }

    constexpr EStage Stage(int64 Age) { return StageAt(Age, LightMs, HeavyMs, FullMs); }
    constexpr int32 Power(int64 Age)
    {
        return PowerAt(Age, FullMs, Defaults::ChargePower, Defaults::ChargeStepMs);
    }
}

// 预演时先取客户端当前版本。收到权威按压帧后，准星和动作改用该次实际分档。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHChargeTiming
{
    GENERATED_BODY()
    UPROPERTY() int32 LightMs = GH::Melee::LightMs;
    UPROPERTY() int32 HeavyMs = GH::Melee::HeavyMs;
    UPROPERTY() int32 FullMs = GH::Melee::FullMs;
    // 仅用于无按压编号的定时动作和调试曲线，玩家按住时满蓄封顶。
    UPROPERTY() int32 TimeoutMs = GH::Melee::TimeoutMs;
    GH::Melee::EStage Stage(int64 Age) const
    {
        return GH::Melee::StageAt(Age, LightMs, HeavyMs, FullMs);
    }
};

struct FGHPressRules
{
    FGHChargeTiming Timing;
    FGHMeleeRules Melee;
    int32 Life = 0;
    int32 BufferMs = GH::Defaults::BufferMs;
    int32 StrikeMs = GH::Defaults::StrikeMs, StrikeEvadeMs = GH::Defaults::StrikeEvadeMs;
    int32 ComboOpenMs = GH::Defaults::ComboOpenMs, ComboCloseMs = GH::Defaults::ComboCloseMs;
    int32 HeavyDurationMs = GH::Defaults::HeavyDurationMs, HeavyEvadeMs = GH::Defaults::HeavyEvadeMs;
    int32 Damage[3]{GH::Defaults::FirstPower, GH::Defaults::SecondPower, GH::Defaults::ThirdPower};
    int32 ChargePower = GH::Defaults::ChargePower, ChargeStepMs = GH::Defaults::ChargeStepMs;
    int32 TapPower(uint8 Step) const
    {
        // 沿用首击、中段、终结三档数值。剑的两次中段共用第二档。
        return Damage[Step <= 1 ? 0 : Step == GH::Melee::LightSteps(Melee.Shape.bSword) ? 2 : 1];
    }
    int32 Power(int64 Age) const
    {
        return GH::Melee::PowerAt(Age, Timing.FullMs, ChargePower, ChargeStepMs);
    }
};

// 只复制有持续时间的战斗动作。翻滚、滑铲和骑乘从各自的权威组件读入。
UENUM()
enum class EGHMotion : uint8
{
    Idle, Strike, Charge, Heavy, Dash, Roll, Slide, Tool, Equip, Interact, Mount, Dismount, Jump, Guard, MultiHit, Pickup
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHActionFrame
{
    GENERATED_BODY()
    UPROPERTY() EGHMotion Motion = EGHMotion::Idle;
    UPROPERTY() int32 SkillId = 0;
    UPROPERTY() uint8 Combo = 0;
    UPROPERTY() int32 Serial = 0;
    // 帧版本会随输入缓存更新。启动序号与来源按压只在真正换招时写入。
    UPROPERTY() int32 Instance = 0;
    UPROPERTY() int32 OriginPress = 0;
    // 本次出手的物品身份、有效窗和切平面朝向不能被后续输入覆盖。
    UPROPERTY() uint8 Tier = 0;
    UPROPERTY() uint8 WeaponEntry = 0;
    UPROPERTY() bool bSword = false;
    UPROPERTY() int32 BeginMs = 0;
    UPROPERTY() int32 EndMs = 0;
    UPROPERTY() FVector_NetQuantizeNormal StrikeDirection = FVector::ZeroVector;
    UPROPERTY() FVector_NetQuantizeNormal StrikeUp = FVector::ZeroVector;
    UPROPERTY() int64 StartedMs = 0;
    UPROPERTY() int32 ParryMs = 0;
    UPROPERTY() FIntPoint First = FIntPoint::ZeroValue;
    UPROPERTY() FIntPoint Second = FIntPoint::ZeroValue;
    // 练习动作按服务端启动快照计时，客户端不读取本地调参值。
    UPROPERTY() int32 DurationMs = 0;
    UPROPERTY() int32 EvadeFromMs = 0;
    UPROPERTY() int32 ComboOpenMs = GH::Defaults::ComboOpenMs;
    UPROPERTY() int32 ComboCloseMs = GH::Defaults::ComboCloseMs;
    // 剑重击松手时已完成的起手比例，后续按压不能改变本刀的播放起点。
    UPROPERTY() uint8 SwordWind = 0;
    UPROPERTY() FGHChargeTiming Timing;
    // 按下不覆盖正在执行的动作，松开后才决定普攻、连段或重击。
    UPROPERTY() int32 PressId = 0;
    UPROPERTY() int64 PressedMs = 0;
    UPROPERTY() int32 QueuedId = 0;
    UPROPERTY() int64 ExpiresMs = 0;
    // 只属于当前这一刀，松开右键或换招即失效。真正举剑时才开启防御和招架。
    UPROPERTY() bool bGuardQueued = false;

    // 角色沿球面移动时，脚下朝向、姿态和命中检测沿用同一条起招方向。
    FVector StrikeForward(const FVector& Up) const
    {
        const FQuat Transport = FQuat::FindBetweenNormals(StrikeUp.GetSafeNormal(), Up);
        return FVector::VectorPlaneProject(Transport.RotateVector(StrikeDirection), Up).GetSafeNormal();
    }
};

// 同一时刻的可见动作。只给表现和监控读取，不能用来提交判定。
struct FGHActionView
{
    FGHActionFrame Frame;
    int32 Life = 0;
    int64 AgeMs = 0;
    int64 HeldMs = -1;
    uint8 PrepareCombo = 1;
    float Phase = 0;
    bool bPredicted = false;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHActions : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHActions();
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

    bool Allows(EGHMotion Move) const;
    EGHMotion Current(float* Phase = nullptr) const;
    FGHActionView View() const;
    static FGHActionView Describe(const FGHActionFrame& Frame, int64 Time);
    uint8 Combo() const;
    int32 ChargePercent() const;
    const FGHChargeTiming& ChargeTiming() const { return Visible().Timing; }
    int32 Power(bool bHeavy) const;
    const FGHActionFrame& AuthorityFrame() const { return Authoritative; }
    // 专服调试指令绑定角色生命代次，换代后自动失效。
    int32 InvincibleLife = 0;
    int32 InfiniteStaminaLife = 0;
    int32 Life() const { return LifeId; }
    const FGHCounterReport& LastCounter() const { return Counter; }
    bool StartTraining(EGHMotion Move, AGHTrainingBeast& Beast);
    UFUNCTION(Server, Reliable)
    void ServerSwordGuard(bool bRaised, int32 ExpectedLife);
    void InterruptForEvade();
    int64 HeldMs() const;
    bool Press(int32 Id, AGHBeast* Beast);
    bool Release(int32 Id, int32 Encounter, AGHBeast* Beast);
    bool CancelPress(int32 Id);
    void OnHeldChange();
    void CancelLocalMelee();
    void Commit(EGHMotion Move, const FGHSkillDefinition* Skill = nullptr);
    void Clear();

    // 本地表现预测不改写服务器帧、体力、伤害或库存。
    void Predict(EGHAction Command, int32 Request, int32 PressId, int32 SkillId = 0);
    void Resolve(int32 Request, const FGHActionFrame& Frame);
    bool IsPredicting() const { return PredictionId > 0; }
    void Input(EGHMotion Move);
    bool HasBuffer() const;
    void ClearBuffer();

    void PublishImpact(FGHImpactEvent Event);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnImpact, AGHPlanetCharacter&, const FGHImpactEvent&);
    static FOnImpact Impact;

private:
    friend class FGHTrainingTest;
    friend class FGHMeleeContactTest;
    friend class AGHPlanetCharacter;
    int64 ImpactSequence = 0;
    UFUNCTION(Client, Reliable) void ClientImpact(const FGHImpactEvent& Event);
    UFUNCTION(NetMulticast, Unreliable) void MulticastImpact(const FGHImpactEvent& Event);
    UPROPERTY(Replicated) int32 LifeId = 1;
    UPROPERTY(Replicated) FGHCounterReport Counter;
    int32 Poise = INDEX_NONE;
    FGHGuardRules Guard;
    int64 NextSwordParryMs = 0;
    void RaiseSwordGuard();
    void CancelQueuedGuard();

    // 同一招共用角色、生命代次和动作序号。每个目标独立记录已结算的段。
    struct FSwingTarget
    {
        TWeakObjectPtr<AGHTrainingBeast> Beast;
        int32 Encounter;
        uint8 HitMask = 0;
    };
    struct FSwing
    {
        int32 Serial = 0;
        int32 Life = 0;
        int64 ProgressMs = 0;
        FGHMultiHitRules Rules;
        TArray<FSwingTarget, TInlineAllocator<1>> Targets;
    };
    FSwing Swing;
    void AdvanceSwing();
    bool TrySegment(FSwingTarget& Target, uint32 Segment);
    UPROPERTY(ReplicatedUsing=OnRep_Action) FGHActionFrame Authoritative;
    UFUNCTION() void OnRep_Action();
    FGHActionFrame Confirmed;
    FGHActionFrame Predicted;
    int32 PredictionId = 0;
    TWeakObjectPtr<AGHBeast> PressBeast;
    int32 PressEncounter = 0;
    FGHPressRules PressRules;
    bool CapturePress(FGHActionFrame& Frame, const AGHPlanetCharacter& Pawn, int32 Id, int64 Time);
    // 仅 Authoritative.QueuedId 有效时读取，后一次按压不能改写这份松手快照。
    struct FQueuedMelee
    {
        FGHPressRules Rules;
        int32 HeldMs = 0;
        int32 Encounter = 0;
        TWeakObjectPtr<AGHBeast> Beast;
    };
    FQueuedMelee Queued;
    // 只在本次判定内借用帧和规则。缓存以松手时长复原按下时刻，接招窗口仍按执行时刻计算。
    struct FMeleeRelease
    {
        const FGHActionFrame& Before;
        const FGHPressRules& Rules;
        int64 Time;
        int64 HeldMs = Time - Before.PressedMs;
        GH::Melee::EStage Tier = Before.Timing.Stage(HeldMs);
        EGHMotion Move = Tier == GH::Melee::EStage::Tap ? EGHMotion::Strike : EGHMotion::Heavy;
        FGHActionFrame Queue() const;
        bool YieldsToQueue() const
        {
            return Move == EGHMotion::Strike && Before.QueuedId && Time < Before.ExpiresMs;
        }
    };
    enum class EMeleePlan : uint8 { Start, Queue, Drop };
    bool CanSwitch(const FGHActionFrame& Frame, EGHMotion Move) const;
    EMeleePlan PlanMelee(const FMeleeRelease& Shot, bool bPredict = false) const;
    FGHActionFrame NextMelee(const FMeleeRelease& Shot) const;
    void Publish(const FGHActionFrame& Frame);
    // 动作时钟和窗口只读同一 Instance 的 Authoritative，不能读取后来覆盖的 PressRules。
    struct FActiveMelee
    {
        int32 Instance = 0, Life = 0, Encounter = 0, Power = 0;
        int64 ProgressMs = 0;
        TWeakObjectPtr<AGHBeast> Target;
        // 同一刀可跨多个移动步命中不同的兽，已结算的实体不会因离开再进入而重复受伤。
        TArray<TWeakObjectPtr<AGHBeast>, TInlineAllocator<4>> HitBeasts;
        FGHMeleeShape Shape;
        FGHMeleeControl Control;
    };
    FActiveMelee Active;
    bool bCommittingMelee = false;
    bool TryStartMelee(AGHBeast* Beast, const FMeleeRelease& Shot);
    void AdvanceMelee(int64 Time, bool bInterrupt = false);
    void CancelMelee(EGHMissReason Reason);
    bool HasMeleeWork() const;
    void RefreshTickEnabled();
    void TickMelee();
    void AdvanceMeleeInputs(int64 Time);
    bool TryQueuedMelee(const AGHPlanetCharacter& Pawn, FGHActionFrame& Frame, AGHBeast* Beast, int64 Time);
    // 本机翻滚和疾步共用一个输入位，时限按本地世界时间计算。
    struct FBufferedEvade
    {
        EGHMotion Move = EGHMotion::Idle;
        int32 Priority = 0;
        int64 ExpiresMs = 0;
    };
    FBufferedEvade Buffered;
    void TickBuffer();

    int64 Now() const;
    const FGHActionFrame& Visible() const;
    FGHActionFrame QueuedPress(int64 Time) const;
    FGHActionFrame Next(EGHMotion Move, const FGHSkillDefinition* Skill = nullptr) const;
    void Dispatch(EGHMotion Move);
};
