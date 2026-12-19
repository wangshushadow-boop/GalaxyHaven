#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/GHTrainingRules.h"
#include "GHActions.generated.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGHBeast;
class UGHJourney;
enum class EGHAction : uint8;

namespace GH::Melee
{
    constexpr int64 LightMs = 200, HeavyMs = 600, FullMs = 1200, TimeoutMs = 3500;
    constexpr int64 BufferMs = 220;
    enum class EStage : uint8 { Tap, Light, Heavy, Full, Expired };

    constexpr EStage Stage(int64 Age)
    {
        return Age < LightMs ? EStage::Tap : Age < HeavyMs ? EStage::Light :
               Age < FullMs ? EStage::Heavy : Age < TimeoutMs ? EStage::Full : EStage::Expired;
    }

    constexpr int32 Power(int64 Age)
    {
        return 30 + int32(FMath::Clamp<int64>(Age, 0, FullMs) / 40);
    }
}

// 只复制有持续时间的战斗动作。翻滚、滑铲和骑乘从各自的权威组件读入。
UENUM()
enum class EGHMotion : uint8
{
    Idle, Strike, Charge, Heavy, Dash, Roll, Slide, Tool, Equip, Interact, Mount, Dismount, Jump, Guard, MultiHit
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHActionFrame
{
    GENERATED_BODY()
    UPROPERTY() EGHMotion Motion = EGHMotion::Idle;
    UPROPERTY() uint8 Combo = 0;
    UPROPERTY() int32 Serial = 0;
    UPROPERTY() int64 StartedMs = 0;
    // 练习动作按服务端启动快照计时，客户端不读取本地调参值。
    UPROPERTY() int32 DurationMs = 0;
    UPROPERTY() int32 EvadeFromMs = 0;
    // 按下不覆盖正在执行的动作，松开后才决定普攻、连段或重击。
    UPROPERTY() int32 PressId = 0;
    UPROPERTY() int64 PressedMs = 0;
    UPROPERTY() int32 QueuedId = 0;
    UPROPERTY() int64 ExpiresMs = 0;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHActions : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHActions();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

    bool Allows(EGHMotion Move) const;
    EGHMotion Current(float* Phase = nullptr) const;
    uint8 Combo() const;
    int32 ChargePercent() const;
    int32 Power(bool bHeavy) const;
    const FGHActionFrame& AuthorityFrame() const { return Authoritative; }
    int32 Life() const { return LifeId; }
    const FGHCounterReport& LastCounter() const { return Counter; }
    bool StartTraining(EGHMotion Move, AGHTrainingBeast& Beast);
    void InterruptForEvade();
    int64 HeldMs() const;
    bool Press(int32 Id, AGHBeast& Beast);
    bool Release(int32 Id, int32 Encounter, AGHBeast& Beast);
    bool CancelPress(int32 Id);
    void CancelLocalMelee();
    void Commit(EGHMotion Move);
    void Clear();

    // 本地表现预测不改写服务器帧、体力、伤害或库存。
    void Predict(EGHAction Command, int32 Request);
    void Resolve(int32 Request, const FGHActionFrame& Frame);
    bool IsPredicting() const { return PredictionId > 0; }
    void Input(EGHMotion Move);
    bool HasBuffer() const;
    void ClearBuffer();

private:
    friend class FGHTrainingTest;
    friend class AGHPlanetCharacter;
    UPROPERTY(Replicated) int32 LifeId = 1;
    UPROPERTY(Replicated) FGHCounterReport Counter;
    int32 Poise = INDEX_NONE;
    FGHGuardRules Guard;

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
    TWeakObjectPtr<AGHBeast> QueuedBeast;
    int32 PressEncounter = 0;
    int32 QueuedEncounter = 0;
    void Publish(const FGHActionFrame& Frame);
    void TickMelee();
    EGHMotion Buffered = EGHMotion::Idle;
    int64 Expires = 0;

    int64 Now() const;
    const FGHActionFrame& Visible() const;
    FGHActionFrame Next(EGHMotion Move) const;
    void Dispatch(EGHMotion Move);
};
