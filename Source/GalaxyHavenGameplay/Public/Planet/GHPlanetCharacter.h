#pragma once

#include "Action/GHActorIntent.h"
#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "Planet/GHTerrainToolComponent.h"
#include "Planet/GHEquipment.h"
#include "Planet/GHAntiGravity.h"
#include "Combat/GHRangedComponent.h"
#include "Action/GHActions.h"
#include "Mount/GHMountComponent.h"
#include "Building/GHConstructionComponent.h"
#include "Building/GHWinchComponent.h"
#include "Shared/GHResult.h"
#include "GHPlanetCharacter.generated.h"

UENUM()
enum class EGHTraversal : uint8 { None, Roll, Slide, Climb };

UENUM()
enum class EGHShipPhase : uint8 { Grounded, Flying, Landing };

// 开始时间供旁观者定位相位，移动时间戳供操作者匹配预测步。仅在动作切换时复制。
USTRUCT()
struct FGHTraversalState
{
    GENERATED_BODY()
    UPROPERTY() EGHTraversal Action = EGHTraversal::None;
    UPROPERTY() double Started = 0.;
    UPROPERTY() float MoveTime = 0.f;
    UPROPERTY() float Duration = 0.f;
    UPROPERTY() float Cooldown = 0.f;
    UPROPERTY() float BaseSpeed = 0.f;
    UPROPERTY() float Curve = 0.f;
    // 后滚时记录起步方向相对于角色正面的夹角，正向翻滚和滑铲为零。
    UPROPERTY() int16 BackRollDegrees = 0;
    float Phase(double ServerTime) const
    {
        return Action != EGHTraversal::None && Duration > 0.f ?
            FMath::Clamp(float(ServerTime - Started) / Duration, 0.f, 1.f) : 0.f;
    }
};

// 同步到拥有者的控制快照。换控更新操作者，原地换绑还会更新会话。
USTRUCT()
struct FGHControlState
{
    GENERATED_BODY()
    UPROPERTY() uint32 Id = 0;
    UPROPERTY() uint32 Binding = 0;
};

class AGHGroundItem;
class UGHVitals;
class UGHPlanetInstance;
struct FGHDashCast;

// 角色移动使用 UE 厘米坐标。地表碰撞和重力方向由当前星球提供。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHPlanetCharacter : public ACharacter, public IAbilitySystemInterface
{
    GENERATED_BODY()

public:
    AGHPlanetCharacter(const FObjectInitializer& Initializer);
    virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
    virtual void PossessedBy(AController* NewController) override;
    virtual void OnRep_Controller() override;
    virtual void PawnClientRestart() override;
    // 每次接管建立新控制期，复活仅改变生命代次。零表示尚未收到控制权。
    uint32 ControlId() const { return ControlEpoch.Id; }
    void RebindPlayer();
    bool MatchesControl(uint32 Control) const;
    bool CanSendInput() const { return GetNetMode() == NM_Client && MatchesControl(ControlId()); }
    int32 Health() const;
    void DrainHealth(int32 Applied, int32 RateBp);
    EGHDefenseOutcome ReceiveCounterattack(const AActor& Attacker, const FGHCounterInput& Rules);
    int32 Stamina() const;
    bool RiposteReady() const;
    // 仅专服 AI 控制器完成接管后可授权。未指定疾步时只开放近战。
    bool AuthorizeCombatAI(const AController& AI, int32 DashSkill = 0);
    bool IsCombatAI() const;
    bool IsCombatant() const { return IsPlayerControlled() || IsCombatAI(); }
    bool GrantSkill(int32 SkillId);
    bool HasSkill(int32 SkillId) const;
    bool KnowsDash(int32 SkillId) const;
    int64 DashCooldownMs(int32 SkillId) const;
    bool TryDash(const FGHActorAuthority& Source, FGHSkillDefinition Skill, bool* bInsufficientStamina = nullptr,
        TOptional<FVector> Direction = {});
    bool PrepareTransfer(const FBox& Area);
    bool HasGroundSupport(float Clearance) const;
    bool CanTakeOff() const;
    bool CanFlyHere() const;
    bool CrossesFlightExclusion(FVector From, FVector To) const;
    UGHActions& Actions() const { return *ActionState; }
    bool IsPiloting() const { return ShipPhase != EGHShipPhase::Grounded; }
    bool IsShipLanding() const { return ShipPhase == EGHShipPhase::Landing; }
    // 能力由出生时的组件决定，切换控制器不增删复制子对象。
    UGHRangedComponent* Ranged() const { return RangedWeapons; }
    UGHMountComponent* Mount() const { return Vehicle; }
    UGHAntiGravity* AntiGravity() const { return FlightPack; }
    UGHConstructionComponent* Construction() const { return ConstructionState; }
    UGHWinchComponent* WinchTool() const { return Winch; }
    UGHTerrainToolComponent* TerrainTool() const { return Terrain; }
    bool IsMounted() const { return Vehicle && Vehicle->IsMounted(); }
    int32 SeatRevision() const { return Vehicle ? Vehicle->SeatRevision() : 0; }
    bool IsUsingAntiGravity() const { return FlightPack && FlightPack->Active(); }
    bool IsDrawingBow() const { return RangedWeapons && RangedWeapons->DrawingBow(); }
    bool IsReloading() const { return RangedWeapons && RangedWeapons->Reloading(); }
    void CancelActions();
    bool MatchesPickupDraw(int32 DrawRequest) const { return !IsDrawingBow() || RangedWeapons->BowRequest() == DrawRequest; }
    UFUNCTION(Server, Reliable)
    void ServerPickUp(const FGHActionEpoch& Epoch, AGHGroundItem* Item, int32 ExpectedCount, int32 DrawRequest = 0);
    UFUNCTION(Client, Reliable)
    void ClientPickupFailed(const FGHActionEpoch& Epoch, EGHResult Result);
    EGHHeldItem HeldItem() const { return Equipment->HeldItem(); }
    UGHEquipmentComponent& Hands() const { return *Equipment; }
    void SetSprinting(bool bSprint);
    void RequestClimbJump(bool bEnable);
    virtual void CheckJumpInput(float DeltaTime) override;
    virtual void OnJumped_Implementation() override;
    virtual void ResetJumpState() override;
    float AirJumpAge() const;
    void SetDebugSprint(float Value);
    float DebugSprint() const { return SprintOverride; }
    void SetAiming(bool bAim);
    void RequestRoll(bool bEnable);
    bool HasPendingRoll() const;
    float RollCooldown() const;
    float GetTraversalDuration() const;
    EGHTraversal GetTraversal(float* Phase = nullptr) const;
    bool GetBackRoll(float Phase, float& Yaw, float& Progress) const;
    void ShowToolFeedback(bool bSuccess, const FText& Message, double Duration);
    FText GetToolFeedback() const;
    bool WasToolRejected() const { return bRejected; }
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void UnPossessed() override;

protected:
    FTransform LandingPose;
    UPROPERTY() TObjectPtr<UGHRangedComponent> RangedWeapons;
    UPROPERTY() TObjectPtr<UGHMountComponent> Vehicle;
    UPROPERTY() TObjectPtr<UGHAntiGravity> FlightPack;
    UPROPERTY() TObjectPtr<UGHConstructionComponent> ConstructionState;
    UPROPERTY() TObjectPtr<UGHWinchComponent> Winch;
    UPROPERTY() TObjectPtr<UGHTerrainToolComponent> Terrain;

private:
    UPROPERTY(ReplicatedUsing=OnRep_ControlEpoch) FGHControlState ControlEpoch;
    UFUNCTION() void OnRep_ControlEpoch(const FGHControlState& Previous);
    void AdvanceControl() { if (!++ControlEpoch.Id) ++ControlEpoch.Id; }
    void RestoreLoadout(AController& ControllerOwner);
    void SyncClientBinding();
    void ResetInput(bool bSameOwner);
    void ResetTools(bool bSameOwner);
    void ResetTraversal();
    void ResetLife();
    bool bCombatAI = false;
    int32 AIDashSkill = 0;
    bool CanUseSkill(int32 SkillId) const;
    bool InstallSkill(int32 SkillId);
    bool RestoreSkills(TConstArrayView<int32> Learned);
    bool SyncSkills(TConstArrayView<int32> Learned);
    TWeakObjectPtr<AController> SkillOwner;
    friend class UGHDashAbility;
    FGHDashCast* PendingDash = nullptr;
    friend struct FGHArrowSource;
    friend class UGHPlayerSession;
    uint32 ArrowSession = 0;
    void EndArrowEffects();
    friend struct FGHDebugCommands;
    friend class FGHTrainingTest;
    friend class FGHWorkOrderNetworkTest;
    friend class FGHMeleeContactTest;
    friend class FGHArcheryTest;
    friend class FGHFlightRecoveryTest;
    void StartStaminaRecovery();
    void ReturnToLanding();
    void RecoverStamina();
    UPROPERTY()
    TObjectPtr<UAbilitySystemComponent> Abilities;
    UPROPERTY()
    TObjectPtr<UGHVitals> Vitals;
    // 传送目的地由专服指定，两端保留当前位置，直到目标碰撞就绪或请求过期。
    FBox TransferArea = FBox(ForceInit);
    double TransferUntil = 0.;
    uint32 TransferId = 0;
    bool bTransferReady = false;
    UFUNCTION(Client, Reliable)
    void ClientPrepareTransfer(uint32 Id, FVector Min, FVector Max);
    UFUNCTION(Server, Reliable)
    void ServerTransferReady(uint32 Id);
    FTimerHandle RecoveryTimer;
    FTimerHandle ReturnTimer;
    friend class UGHActions;
    UPROPERTY() TObjectPtr<UGHActions> ActionState;
    friend class UGHShipComponent;
    void SetShipPhase(EGHShipPhase Next);
    void CheckShipLanding();
    FTimerHandle ShipTimer;
    FVector LandingCheckpoint = FVector::ZeroVector;
    double LandingProgressTime = 0.;
    bool bLandingAtSpawn = false;
    UPROPERTY(ReplicatedUsing=OnRep_ShipPhase) EGHShipPhase ShipPhase = EGHShipPhase::Grounded;
    UFUNCTION() void OnRep_ShipPhase(EGHShipPhase Previous);

    UPROPERTY()
    TObjectPtr<UGHEquipmentComponent> Equipment;
    friend class UGHPlanetMovement;
    UPROPERTY(Replicated)
    double AirJumpStarted = -1.;
    UPROPERTY(ReplicatedUsing=OnRep_DebugSprint)
    float SprintOverride = 0.f;
    UFUNCTION()
    void OnRep_DebugSprint();
    UPROPERTY(ReplicatedUsing=OnRep_Traversal)
    FGHTraversalState Traversal;
    UFUNCTION()
    void OnRep_Traversal();

    double FeedbackUntil = 0;
    bool bRejected = false;
    FText ToolFeedback;
    friend class AGHHomeScene;
};

// 探索者预设只装配组件。移动、交互、战斗和生命期仍由同一个人形角色执行。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHExplorerCharacter : public AGHPlanetCharacter
{
    GENERATED_BODY()
public:
    AGHExplorerCharacter(const FObjectInitializer& Initializer);

private:
    friend class AGHHomeScene;
    static AGHExplorerCharacter* Land(APlayerController& Player, const UGHPlanetInstance& Instance, FVector FocusCm);
};
