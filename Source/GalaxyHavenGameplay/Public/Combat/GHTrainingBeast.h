#pragma once

#include "CoreMinimal.h"
#include "Combat/GHBeast.h"
#include "Combat/GHTrainingRules.h"
#include "Combat/GHMonsterCatalog.h"
#include "GHTrainingBeast.generated.h"

class AController;
class AGHPlanetCharacter;
class UGHBeastBrain;
enum class EGHResult : uint8;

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
    int32 MonsterId() const { return DefinitionId; }
    bool ChangeMonster(int32 Id);
    EGHBeastPhase Phase() const { return CurrentPhase; }
    virtual bool CanReach(const AGHPlanetCharacter& Character) const override;
    virtual bool AllowsTarget(const AGHPlanetCharacter& Shooter, const FGHTargetScope* Scope) const override;
    virtual double MeleeRadius(const FGHMeleeShape& Shape) const override;
    virtual int32 TargetPriority(bool) const override { return 1; }
    int32 Counterattacks() const { return VolleyCount; }
    virtual FGHCounterInput CounterInput() const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDefeated, AGHTrainingBeast&, const TArray<AGHPlanetCharacter*>&);
    static FOnDefeated Defeated;

    // 表现订阅方只在客户端模块中注册，不在专用服构建模型。
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnAppeared, AGHTrainingBeast&);
    static FOnAppeared Appeared;

private:
    UPROPERTY(Replicated) int32 DefinitionId = GH::Monsters::DefaultMonster;
    // 首次生成及复活由服务端按怪物目录填入，再与本次生命一起同步。
    UPROPERTY(Replicated) int32 LifeHealth = 0;
    friend class FGHTrainingTest;
    friend class AGHFieldStation;
    friend struct FGHDebugCommands;
    friend struct FGHBeastTask;
    friend struct FGHBeastCondition;
    static EGHResult SpawnNear(AGHPlanetCharacter& Character, int32 Id, int32 InitialEncounter, AGHTrainingBeast*& OutBeast);
    bool TickBrain(float DeltaSeconds);
    virtual void RecordHit(AGHPlanetCharacter& Character, int32 Applied, bool bRanged) override;
    virtual void NotifyDefeat(AGHPlanetCharacter& Killer, double DefeatTime) override;
    virtual void ApplyControl(FVector Direction, const FGHMeleeControl& Rules) override;
    double StaggerUntil = 0.;
    void SensePlayers();
    const FGHMonsterDefinition* Definition() const;
    void StartWarning();
    TOptional<FGHTrainingSnapshot> Warning;
    bool bResolvingVolley = false;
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
        FParticipant(AGHPlanetCharacter& Character, bool bMeleeHit);
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        TWeakObjectPtr<AController> Controller;
        int32 Life;
        // 同一控制者的同一生命只登记一次。近战须持续在场，弓箭和枪械按远程命中时限保留。
        bool bMelee;
        double RangedUntil = 0.;
        struct FPresence
        {
            AGHPlanetCharacter* Character = nullptr;
            bool bRanged = false;
        };
        // 感知与反击使用当前时刻，击败结算传入实际致命伤时刻与奖励范围。
        FPresence Resolve(double At, const FVector* Center = nullptr, double RangeSq = 0.) const;
        bool operator==(const FParticipant& Other) const
        {
            return Pawn == Other.Pawn && Controller == Other.Controller && Life == Other.Life;
        }
    };
    TArray<FParticipant> Participants;
    TArray<FParticipant> Targets;
    TArray<FParticipant> Warned;
};
