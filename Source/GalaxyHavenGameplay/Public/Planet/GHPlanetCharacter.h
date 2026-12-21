#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "Abilities/GHSkillCatalog.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHEquipment.h"
#include "Action/GHActions.h"
#include "Mount/GHMountComponent.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHConstruction.h"
#include "Building/GHWallCatalog.h"
#include "Building/GHWinch.h"
#include "GHPlanetCharacter.generated.h"

UENUM()
enum class EGHTraversal : uint8 { None, Roll, Slide };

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

class AGHGalaxyGameState;
class AGHBeast;
class UGHVitals;
struct FGHDashCast;
namespace GH::Building { struct FImpact; struct FBlockPlan; }
namespace GH::Planet
{
    enum class EBrushResult { Ready, Miss, TooFar, Overlap, Blocked };
}

// 角色移动使用 UE 厘米坐标。地表碰撞来自当前家园，重力方向只取决于球心。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHPlanetCharacter : public ACharacter, public IAbilitySystemInterface
{
    GENERATED_BODY()

public:
    AGHPlanetCharacter(const FObjectInitializer& Initializer);
    virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
    virtual void PossessedBy(AController* NewController) override;
    virtual void OnRep_Controller() override;
    int32 Health() const;
    int32 Stamina() const;
    bool KnowsDash(int32 SkillId = GH::Skills::DefaultDash) const;
    int64 DashCooldownMs(int32 SkillId = GH::Skills::DefaultDash) const;
    bool LearnDash(int32 SkillId = GH::Skills::DefaultDash);
    bool TryDash(int32 SkillId = GH::Skills::DefaultDash, bool* bInsufficientStamina = nullptr);
    UGHActions& Actions() const { return *ActionState; }
    UGHMountComponent& Mount() const { return *Vehicle; }
    void CancelActions();
    EGHHeldItem HeldItem() const { return Equipment->HeldItem(); }
    UGHEquipmentComponent& Hands() const { return *Equipment; }
    void Equip(EGHHeldItem Item);
    void EquipEntry(uint8 Entry);
    void SetSprinting(bool bSprint);
    void SetDebugSprint(float Value);
    float DebugSprint() const { return SprintOverride; }
    void SetAiming(bool bAim);
    void RequestRoll(bool bEnable);
    bool HasPendingRoll() const;
    float RollCooldown() const;
    float GetTraversalDuration() const;
    EGHTraversal GetTraversal(float* Phase = nullptr) const;
    bool GetBackRoll(float Phase, float& Yaw, float& Progress) const;
    GH::Planet::EBrushResult TraceBrush(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim, FHitResult& Hit) const;
    UFUNCTION(Server, Reliable)
    void ServerEditTerrain(uint8 Tool, FVector_NetQuantize10 Eye, FVector_NetQuantizeNormal Aim,
        FVector_NetQuantize10 ExpectedHit, int32 InventoryRevision, uint8 RadiusSteps, int32 TuningRevision=0,
        int32 TargetPiece=0, AActor* MovingTarget=nullptr, int32 BuildVersion=0);

    FText GetBrushFeedback() const;
    bool WasBrushRejected() const { return bRejected; }
    TArray<FIntVector> EditTerrain(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
        const FVector* ExpectedHit = nullptr, FText* Feedback = nullptr);
    GH::Building::EPlacement PreviewBuild(FVector Eye, FVector Aim, GH::Building::EPart Part, int32 Turns,
        GH::Building::FPiece& Plan, FGHBuildRequest& Request, bool bFreeGround = false, int32 LiftSteps = 0,
        int32 Rotation = 0, int32 PreferredSlot = INDEX_NONE, int32 GuideId = 0, FText* Hint = nullptr, int32 PreferredLevel = GH::Building::AutoLevel, FGHPartSpec Spec = {}) const;
    GH::Building::EPlacement PlanBatch(FVector Eye, FVector Aim, FVector EndAim, EGHBuildRecipe Mode,
        GH::Building::EPart Part, int32 Turns, int32 PreferredLevel, GH::Building::FConstructionPlan& Plan,
        FGHBuildRequest& Request, FText* Hint = nullptr, int32 LiftSteps = 0, FGHPartSpec Spec = {}) const;
    GH::Building::EPlacement PreviewBatch(FVector Eye, FVector Aim, FVector EndAim, EGHBuildRecipe Mode,
        GH::Building::EPart Part, int32 Turns, int32 PreferredLevel, TArray<GH::Building::FPiece>& Plan,
        FGHBuildRequest& Request, FText* Hint = nullptr, int32 LiftSteps = 0, FGHPartSpec Spec = {}) const;
    GH::Building::EPlacement PreviewDismantle(FVector Eye, FVector Aim, GH::Building::FPiece& Plan,
        FGHBuildRequest& Request) const;
    GH::Building::EPlacement PreviewJoint(FVector Eye, FVector Aim, uint8 JointIndex,
        GH::Building::FPiece& Plan, FGHBuildRequest& Request, FVector* Marker = nullptr) const;
    GH::Building::EPlacement PreviewBlast(FVector Eye, FVector Aim, GH::Building::FPiece& Plan,
        FGHBuildRequest& Request, TArray<int32>* Targets = nullptr) const;
    GH::Building::EPlacement PreviewMaterialSwap(FVector Eye, FVector Aim, uint8 Material,
        GH::Building::FPiece& Preview, FGHBuildRequest& Request, GH::Building::FConstructionCost* Quote = nullptr) const;
    GH::Building::EPlacement PreviewReplacement(FVector Eye, FVector Aim, bool bDoor,
        GH::Building::FPiece& Preview, FGHBuildRequest& Request, int32 WallDefinitionId = GH::Building::DefaultStoneWall,
        GH::Building::FWallEdit* Edit = nullptr) const;
    GH::Building::EPlacement PreviewWall(FVector Eye, FVector Aim, FVector EndAim, EGHBuildAction Action,
        GH::Building::FPiece& Plan, FGHBuildRequest& Request, GH::Building::FWallEdit* Edit = nullptr,
        GH::Building::Wall::EOpening Opening = GH::Building::Wall::EOpening::Free) const;
    GH::Building::EPlacement PreviewBlock(FVector Eye, FVector Aim, FVector EndAim, GH::Building::Block::ETool Tool,
        uint8 Material, GH::Building::FPiece& Plan, FGHBuildRequest& Request) const;
    // 只向瞄准此格的玩家返回耐久。未收到当前构件和格子的有效结果时返回 false。
    bool InspectBlock(const FGHBuildRequest& Request, int32& HP, int32& MaxHP);
    int32 SubmitBuild(const FGHBuildRequest& Request);
    GH::Building::EPlacement PreviewWinch(FVector Eye, FVector Aim, FGHBuildRequest& Request,
        FGHWinchPoint* Point = nullptr) const;
    int32 SubmitWinchControl(EGHBuildAction Action);
    const FGHWinchState& GetWinch() const { return Winch; }
    int32 GetWinchPoints(FVector& A, FVector& B) const;
    const FGHBuildReply& GetBuildReply() const { return LastBuildReply; }

    UFUNCTION(Server, Reliable)
    void ServerBuild(const FGHBuildRequest& Request, int32 Operation);

    // 由服务端模块注册。共享模块不依赖专属模块。
    DECLARE_DELEGATE_RetVal_ThreeParams(GH::Building::EPlacement, FBuildDecision,
        AGHPlanetCharacter&, const FGHBuildRequest&, int32&);
    static FBuildDecision BuildAuthority;

    GH::Building::EPlacement Build(FVector Eye, FVector Aim, GH::Building::EPart Part, int32 Turns,
        GH::Building::FPiece& Plan, bool bCommit);
    GH::Building::EPlacement Dismantle(FVector Eye, FVector Aim, GH::Building::FPiece& Plan, bool bCommit);
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void UnPossessed() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    friend class UGHDashAbility;
    FGHDashCast* PendingDash = nullptr;
    friend class AGHTrainingBeast;
    friend struct FGHDebugCommands;
    friend class UGHWildlife;
    friend class FGHTrainingTest;
    friend class FGHArcheryTest;
    void ReceiveCounterattack(const AGHBeast& Beast);
    void StartStaminaRecovery();
    void ReturnToLanding();
    void RecoverStamina();
    UPROPERTY()
    TObjectPtr<UAbilitySystemComponent> Abilities;
    UPROPERTY()
    TObjectPtr<UGHVitals> Vitals;
    FTransform LandingPose;
    FTimerHandle RecoveryTimer;
    FTimerHandle ReturnTimer;
    friend class UGHActions;
    bool CommitMelee(AGHBeast& Target, int32 Power, FGHImpactEvent& Event, const FGHMeleeControl& Control);
    UPROPERTY() TObjectPtr<UGHActions> ActionState;
    UPROPERTY() TObjectPtr<UGHMountComponent> Vehicle;

    UPROPERTY()
    TObjectPtr<UGHEquipmentComponent> Equipment;
    uint16 EquipRequest = 0;
    UFUNCTION(Server, Reliable)
    void ServerEquip(uint8 Entry, int32 CatalogVersion, uint16 Request);
    UFUNCTION(Client, Reliable)
    void ClientRestoreHands(uint8 Entry, uint16 Request);
    friend class UGHPlanetMovement;
    UPROPERTY(ReplicatedUsing=OnRep_DebugSprint)
    float SprintOverride = 0.f;
    UFUNCTION()
    void OnRep_DebugSprint();
    UPROPERTY(ReplicatedUsing=OnRep_Traversal)
    FGHTraversalState Traversal;
    UFUNCTION()
    void OnRep_Traversal();

    friend class FGHBuildAuthority;
    friend class UGHBlueprintComponent;
    GH::Building::EPlacement DecideReplacement(const FGHBuildRequest& Request, int32& PieceId);
    GH::Building::EPlacement DecideBlock(const FGHBuildRequest& Request, int32& PieceId);
    double NextBlockShot = 0;
    UFUNCTION(Server, Unreliable)
    void ServerInspectBlock(uint32 Serial, FVector Eye, FVector Aim);
    UFUNCTION(Client, Unreliable)
    void ClientBlockHealth(uint32 Serial, int32 Revision, int32 Target, int64 Cell, int32 HP, int32 Maximum);
    double NextBlockInspect = 0;
    struct FBlockInspection
    {
        uint32 Sent = 0, Accepted = 0;
        int32 Revision = INDEX_NONE, Target = 0;
        int64 Cell = INDEX_NONE;
        int32 Operation = 0;
        int32 HP = 0, Maximum = 0;
        double Updated = 0;
    } Inspection;
    GH::Building::EPlacement PlanBlocks(FVector Eye, FVector Aim, FVector EndAim, GH::Building::Block::ETool Tool,
        uint8 Material, GH::Building::FPiece& Preview, FGHBuildRequest& Actual, GH::Building::FBlockPlan& Out) const;
    friend class AGHGalaxyGameState;
    UPROPERTY(Replicated)
    FGHWinchState Winch;
    double CableLength = 0;
    GH::Building::EPlacement DecideWinch(const FGHBuildRequest& Request, int32& PieceId);
    void RefreshWinch(const TArray<GH::Building::FPiece>& Parts, TConstArrayView<int32> Changed);
    bool StepWinch(const AGHGalaxyGameState& State, double Seconds, int32 Budget, TArray<GH::Building::FImpact>& Batch);
    void ReleaseWinch(const TCHAR* Reason);
    void PublishWinch();

    UFUNCTION(Client, Reliable)
    void ClientBuildResult(int32 Operation, int32 PieceId, int32 Revision, uint8 Result, bool bReplay, EGHBuildAction Action, int32 InventoryRevision, FGuid SiteId);

    int32 NextBuildOperation = 0;
    int32 LastProcessedBuild = 0;
    struct FBuildReceipt
    {
        FGHBuildReply Reply;
        FGHBuildRequest Request;
    };
    TMap<int32, FBuildReceipt> BuildReceipts;
    FGHBuildReply LastBuildReply;

    UFUNCTION(Client, Reliable)
    void ClientBrushResult(bool bSuccess, const FText& Message);

    double NextEditTime = 0;
    bool DrillObject(const FHitResult& Hit, int32 TargetPiece, AActor* MovingTarget, int32 BuildVersion,
        const GH::Planet::FTerrainBrush& Brush, FText& Feedback);
    bool DrillBlocks(const GH::Building::FPiece& Piece, FVector Point, double Radius);
    GH::Building::EPlacement DamageBlocks(const GH::Building::FPiece& Preview, int32 Power,
        GH::Building::FBlockPlan& Plan);
    double FeedbackUntil = 0;
    bool bRejected = false;
    FText BrushFeedback;
    friend class AGHHomeScene;
    static AGHPlanetCharacter* Land(APlayerController& Player, FVector Origin, double RadiusCm);
    GH::Planet::EBrushResult TraceSite(FVector Eye, FVector Aim, FHitResult& Hit, bool bTerrain = false) const;
};
