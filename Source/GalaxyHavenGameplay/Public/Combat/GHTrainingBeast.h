#pragma once

#include "CoreMinimal.h"
#include "Combat/GHBeast.h"
#include "Combat/GHTrainingRules.h"
#include "Journey/GHQuestCatalog.h"
#include "GHTrainingBeast.generated.h"

class AGHPlanetCharacter;
class UGHBeastBrain;

UENUM()
enum class EGHBeastPhase : uint8 { Idle, Alert, Windup, Strike, Recover, Down };

// 训练兽不改变地形或建筑碰撞，只向实际参与者推送一次击败事件。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHTrainingBeast : public AGHBeast
{
    GENERATED_BODY()

public:
    int32 HealthLimit() const { return LifeHealth; }
    AGHTrainingBeast();
    static AGHTrainingBeast* SpawnNear(AGHPlanetCharacter& Character, int32 Id = GH::Quests::DefaultMonster);
    int32 MonsterId() const { return DefinitionId; }
    bool ChangeMonster(int32 Id);
    EGHBeastPhase Phase() const { return CurrentPhase; }
    virtual bool CanReach(const AGHPlanetCharacter& Character) const override;
    virtual bool CanReceiveArrow(const AGHPlanetCharacter& Shooter) const override;
    int32 Counterattacks() const { return VolleyCount; }
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDefeated, AGHTrainingBeast&, const TArray<AGHPlanetCharacter*>&);
    static FOnDefeated Defeated;

    // 表现订阅方只在客户端模块中注册，不在专用服构建模型。
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnAppeared, AGHTrainingBeast&);
    static FOnAppeared Appeared;

private:
    UPROPERTY(Replicated) int32 DefinitionId = GH::Quests::DefaultMonster;
    // 首次生成及复活由服务端按怪物目录填入，再与本次生命一起同步。
    UPROPERTY(Replicated) int32 LifeHealth = 0;
    friend class AGHPlanetCharacter;
    friend class FGHTrainingTest;
    friend struct FGHDebugCommands;
    friend struct FGHBeastTask;
    friend struct FGHBeastCondition;
    friend class UGHActions;
    virtual void HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit) override;
    virtual void HitByArrow(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit) override;
    virtual void ApplyRangedReaction(FVector Direction, uint8 Tier) override;
    double StaggerUntil = 0.;
    void ApplyHit(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit, bool bArrow);
    void SensePlayers();
    const FGHMonsterDefinition* Definition() const;
    void StartWarning();
    TOptional<FGHTrainingSnapshot> Warning;
    void Retaliate();
    void Respawn();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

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
        // 同一生命只登记一次。近战须持续在场，箭矢按命中时限独立保留。
        bool bMelee;
        double ArrowUntil = 0.;
        AGHPlanetCharacter* Get() const;
        bool operator==(const FParticipant& Other) const { return Pawn == Other.Pawn && Life == Other.Life; }
    };
    TArray<FParticipant> Participants;
    TArray<FParticipant> Targets;
    TArray<FParticipant> Warned;
};
