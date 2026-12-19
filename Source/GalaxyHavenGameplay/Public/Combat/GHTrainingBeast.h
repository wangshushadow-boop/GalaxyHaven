#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GHTrainingBeast.generated.h"

class AGHPlanetCharacter;
class UGHBeastBrain;
namespace gametools::combat { struct StrikeResult; }

UENUM()
enum class EGHBeastPhase : uint8 { Idle, Alert, Windup, Strike, Recover, Down };

// 训练兽不改变地形或建筑碰撞，只向实际参与者推送一次击败事件。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHTrainingBeast : public AActor
{
    GENERATED_BODY()

public:
    static constexpr int32 MaxHealth = 120;
    AGHTrainingBeast();
    static AGHTrainingBeast* SpawnNear(AGHPlanetCharacter& Character);
    int32 Health() const { return HitPoints; }
    int32 Encounter() const { return Generation; }
    EGHBeastPhase Phase() const { return CurrentPhase; }
    bool CanReach(const AGHPlanetCharacter& Character) const;
    int32 Counterattacks() const { return VolleyCount; }
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDefeated, AGHTrainingBeast&, const TArray<AGHPlanetCharacter*>&);
    static FOnDefeated Defeated;

    // 表现订阅方只在客户端模块中注册，不在专用服构建模型。
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnAppeared, AGHTrainingBeast&);
    static FOnAppeared Appeared;
    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnStrike, FVector, bool);
    FOnStrike Strike;

private:
    friend class AGHPlanetCharacter;
    friend class FGHTrainingTest;
    friend struct FGHBeastTask;
    friend struct FGHBeastCondition;
    friend class UGHActions;
    void HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit);
    void SensePlayers();
    void Retaliate();
    void Respawn();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    UFUNCTION(NetMulticast, Unreliable)
    void MulticastStrike(FVector_NetQuantize10 PlayerPosition, bool bCounterattack);

    UPROPERTY(Replicated)
    int32 HitPoints = MaxHealth;
    UPROPERTY(Replicated)
    int32 Generation = 1;
    UPROPERTY(Replicated)
    EGHBeastPhase CurrentPhase = EGHBeastPhase::Idle;
    UPROPERTY(Replicated)
    int32 VolleyCount = 0;

    UPROPERTY(Transient)
    TObjectPtr<UGHBeastBrain> Brain;
    TWeakObjectPtr<AGHPlanetCharacter> Focus;
    struct FParticipant
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        int32 Life;
        AGHPlanetCharacter* Get() const;
        bool operator==(const FParticipant&) const = default;
    };
    TArray<FParticipant> Participants;
    TArray<FParticipant> Warned;
};
