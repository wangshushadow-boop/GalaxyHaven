#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GHActions.generated.h"

class AGHPlanetCharacter;
class UGHJourney;
enum class EGHAction : uint8;

// 只复制有持续时间的战斗动作。翻滚、滑铲和骑乘从各自的权威组件读入。
UENUM()
enum class EGHMotion : uint8
{
    Idle, Strike, Charge, Heavy, Dash, Roll, Slide, Tool, Equip, Interact, Mount, Dismount, Jump
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHActionFrame
{
    GENERATED_BODY()
    UPROPERTY() EGHMotion Motion = EGHMotion::Idle;
    UPROPERTY() uint8 Combo = 0;
    UPROPERTY() int32 Serial = 0;
    UPROPERTY() int64 StartedMs = 0;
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
    bool BeginCharge(int32 Id, int32 Encounter);
    bool IsCharge(int32 Id, int32 Encounter) const;
    void Commit(EGHMotion Move);
    void Clear();

    // 本地表现预测不改写服务器帧、体力、伤害或库存。
    void Predict(EGHAction Command, int32 Request);
    void Resolve(int32 Request, const FGHActionFrame& Frame);
    bool IsPredicting() const { return PredictionId > 0; }
    void Input(EGHMotion Move);
    bool HasBuffer() const { return Buffered != EGHMotion::Idle; }
    void ClearBuffer();

private:
    UPROPERTY(ReplicatedUsing=OnRep_Action) FGHActionFrame Authoritative;
    UFUNCTION() void OnRep_Action();
    FGHActionFrame Confirmed;
    FGHActionFrame Predicted;
    int32 PredictionId = 0;
    int32 ChargeId = 0;
    int32 ChargeEncounter = 0;
    EGHMotion Buffered = EGHMotion::Idle;
    int64 Expires = 0;
    int32 BufferedTarget = 0;

    int64 Now() const;
    const FGHActionFrame& Visible() const;
    FGHActionFrame Next(EGHMotion Move) const;
    void Dispatch(EGHMotion Move);
};
