#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildingImpact.h"
#include "Journey/GHJourneyCatalog.h"
#include "Journey/GHQuestCatalog.h"
#include "Abilities/GHSkillCatalog.h"
#include "Debug/GHDebug.h"
#include "Settings/GHRuleDefaults.h"
#include "GHGalaxyGameState.generated.h"

class AGHHomeScene;
namespace GH::Planet { class FHomeTerrain; }
namespace GH::Building { enum class EApply : uint8; struct FBuildingBatch; class FBuildingGrid; struct FJointCache; }

// 只复制建造规则数据。碰撞体和客户端模型由各端在自己的家园场景生成。
USTRUCT()
struct FGHPlacedPart
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Id = 0;

    UPROPERTY()
    int32 FloorId = 0;

    UPROPERTY()
    int32 Revision = 0;

    UPROPERTY()
    uint8 Kind = 0;

    UPROPERTY()
    uint8 Rotation = 0;

    UPROPERTY()
    int32 HostId = 0;

    UPROPERTY()
    int32 LinkId = 0;

    UPROPERTY()
    TArray<int32> ExtraSupports;

    UPROPERTY()
    FGHPartSpec Spec;

    UPROPERTY() FQuat Twist = FQuat::Identity;
    UPROPERTY() FVector SubCm = FVector::ZeroVector;

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

    UPROPERTY()
    FTransform Floor;

    UPROPERTY()
    uint16 Contacts = 0;

    UPROPERTY()
    bool bRemoved = false;

    UPROPERTY()
    int32 GroupId = 0;

    UPROPERTY()
    FGHDrillShape Drill;

    UPROPERTY()
    TArray<int32> BrokenSupports;

    UPROPERTY()
    TArray<FGHBrokenFace> BrokenFaces;

    UPROPERTY()
    int32 ModuleDamage = 0;

    UPROPERTY()
    TArray<int32> AssemblyPath;
};

// 星图上的导航数据。上游索引指向本次快照中的上一站，主星没有上一站。
USTRUCT()
struct FGHChartPlanet
{
    GENERATED_BODY()

    UPROPERTY()
    FString Id;

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString Arm;

    UPROPERTY()
    FString Resources;

    UPROPERTY()
    FVector2f Position = FVector2f::ZeroVector;

    UPROPERTY()
    int32 DiameterM = 0;

    UPROPERTY()
    int32 Previous = INDEX_NONE;

    UPROPERTY()
    bool bFree = false;

    // 仅在本地补入星图，表面生成参数随共享星球单独下发。
    TOptional<uint32> HomeSeed;
};

USTRUCT()
struct FGHGalaxyChart
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Seed = 0;

    UPROPERTY()
    TArray<FGHChartPlanet> Planets;

    // H1 是本次联调的共享星球，独立于 25 颗公共导航节点。
    UPROPERTY()
    FGHChartPlanet Home;

    UPROPERTY()
    uint32 TerrainSeed = 0;

    UPROPERTY()
    int32 GeneratorVersion = 0;

    // 随星图下发，预览和权威结算始终使用同一半径。
    UPROPERTY()
    double BlastRadius = GH::Defaults::BlastRadius;

    UPROPERTY()
    FGHBuildTuning Placement;

    UPROPERTY()
    bool bFailed = false;
};

UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API AGHGalaxyGameState : public AGameStateBase
{
    GENERATED_BODY()

public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    const FGHGalaxyChart& GetChart() const { return Chart; }
    const FGHJourneyCatalog& GetJourneyCatalog() const { return JourneyCatalog; }
    const FGHSkillCatalog& GetSkillCatalog() const { return SkillCatalog; }
    const FGHQuestCatalog& GetQuestCatalog() const { return QuestCatalog; }
    int32 GetItemCatalogVersion() const { return ItemCatalogVersion; }
    const TOptional<FGHChartPlanet>& GetLocalHome() const { return LocalHome; }
    TSharedPtr<const GH::Planet::FHomeTerrain> GetHomeTerrain() const { return HomeTerrain; }
    const TArray<GH::Building::FPiece>& GetHomePieces() const { return HomePieces; }
    GH::Building::FJointCache& GetJointCache() const;
    const GH::Building::FBuildingGrid* GetBuildingGrid() const;
    FString CheckBuildRules(TOptional<GH::Building::FLoadRules> NewRules, bool bChangeWood, bool bChangeStone) const;
    int32 GetBuildRevision() const { return BuildRevision; }
    double GetBlastRadius() const;
    bool IsBuildingReady() const { return BuildRevision >= 0 && !bWaitingForBuildings; }
#if WITH_DEV_AUTOMATION_TESTS
    void SkipNextBuildDeltaForTest(bool bAfterAck = false)
    {
        bSkipNextDelta = true;
        bDiscardAfterAck = bAfterAck;
    }
    bool ReplaySkippedBuildDeltaForTest();
    bool HasSkippedBuildDeltaForTest() const { return !bSkipNextDelta && !bDiscardAfterAck && !SkippedRecords.IsEmpty(); }
    int32 GetBuildRecoveryCount() const { return RecoveryCount; }
#endif
    int32 GetTerrainRevision() const { return TerrainRevision; }
    FSimpleMulticastDelegate OnHomeGenerationFinished;
    const FText& GetHomeError() const { return HomeError; }
    AGHHomeScene* OpenHome();
    AGHHomeScene* GetHomeScene() const;
    void CloseHome();
    bool BreakJoint(int32 UpperId, int32 LowerId, int32 JointIndex = INDEX_NONE);

private:
    friend class UGHGalaxySubsystem;
    void PublishChart();
    TOptional<uint32> InitialSurfaceCRC;
    friend class AGHHomeScene;
    friend class AGHPlanetCharacter;
    friend class FGHBuildAuthority;
    friend class UGHBlueprintComponent;
    void PublishPieces(TConstArrayView<int32> Indices);
    int32 BuildRevision = 0;
    int32 TerrainRevision = 0;

    // 服务端和客户端分别维护已提交的记录。网络只通过所属控制器发送快照或连续增量。
    TArray<FGHPlacedPart> Buildings;
    friend class UGHBuildingSync;
    static constexpr int32 HistorySize = 32;
    // 每版只编码一次。慢连接持有不可变的在途批次，不会阻挡历史窗口前进。
    TSharedPtr<const GH::Building::FBuildingBatch> BuildHistory[HistorySize];
    TWeakPtr<const GH::Building::FBuildingBatch> BuildSnapshot;
    TMap<uint32,int32> AssemblySamples;
    TSharedPtr<GH::Building::FBuildingGrid> BuildingGrid;
    void UpdateBuildingGrid(TConstArrayView<int32> Changed);
    FSimpleMulticastDelegate OnBuildingsChanged;
    GH::Building::EApply ReceiveBuildings(int32 Base, int32 Revision, TConstArrayView<FGHPlacedPart> Records);
    bool bWaitingForBuildings = false;
#if WITH_DEV_AUTOMATION_TESTS
    bool bSkipNextDelta = false;
    bool bDiscardAfterAck = false;
    int32 RecoveryCount = 0;
    TArray<FGHPlacedPart> SkippedRecords;
#endif

    TWeakObjectPtr<AGHHomeScene> HomeScene;
    TSet<int32> PendingFootings;
    FTimerHandle FootingRetryTimer;
    void RetryFootings();
    void RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty);
    friend class UGHBuildingBox;
    friend class AGHBuildingDebris;
    // 半径用厘米，速度用厘米/秒，冲量阈值和上限由速度乘以质量得到。
    UPROPERTY(Config)
    FGHBuildTuning BuildSettings;

    UPROPERTY(Config)
    double BlastRadiusCm = GH::Defaults::BlastRadius;
    UPROPERTY(Config)
    double BlastSpeed = GH::Defaults::BlastSpeed;
    UPROPERTY(Config)
    double ImpactSpeed = GH::Defaults::ImpactSpeed;
    UPROPERTY(Config)
    double WinchSpeed = GH::Defaults::WinchSpeed;
    UPROPERTY(Config)
    double WinchMaxForce = GH::Defaults::WinchMaxForce;
    UPROPERTY(Config)
    double RockImpactSpeed = GH::Defaults::RockImpactSpeed;
    UPROPERTY(Config)
    double FoundationImpactSpeed = GH::Defaults::FoundationImpactSpeed;
    UPROPERTY(Config)
    double MaxImpulseSpeed = GH::Defaults::MaxImpulseSpeed;
    UPROPERTY(Config)
    int32 ImpactTargetsPerStep = GH::Defaults::ImpactTargetsPerStep;

    bool Dismantle(const GH::Building::FPiece& Target, TFunctionRef<bool()> CommitCost = [] { return true; });
    bool ResolveSupports(TArray<GH::Building::FPiece>& Pending, TArray<int32> Changed,
        TConstArrayView<GH::Building::FImpact> Impacts = {}, const FVector* BlastCenter = nullptr,
        TFunctionRef<bool()> CommitCost = [] { return true; });
    friend class FGHHomeTest;
    friend class FGHHomeSceneTest;
#if WITH_DEV_AUTOMATION_TESTS
    bool bFailDebrisSpawn = false;
#endif
    friend class FGHDebugStructureTest;
    TSharedPtr<GH::Planet::FHomeTerrain> HomeTerrain;
    TArray<GH::Building::FPiece> HomePieces;
    mutable TSharedPtr<GH::Building::FJointCache> JointCache;
    TOptional<FGHChartPlanet> LocalHome;

    friend class AGHInventoryPlayerController;
    friend class UGHTerrainSync;
    FText HomeError;

    UFUNCTION()
    void OnRep_Chart();

    UFUNCTION()
    void OnRep_GameplayRules();

    // 与调试组件的授权和回执分离。普通玩家也要用专服的数值做预测。
    UPROPERTY(ReplicatedUsing=OnRep_GameplayRules)
    FGHDebugSnapshot GameplayRules;

    UPROPERTY(ReplicatedUsing=OnRep_Chart)
    FGHGalaxyChart Chart;
    UPROPERTY(Replicated)
    FGHJourneyCatalog JourneyCatalog;
    UPROPERTY(Replicated)
    FGHSkillCatalog SkillCatalog;
    UPROPERTY(Replicated)
    FGHQuestCatalog QuestCatalog;
    // 两端以同一份物品和资源配置解释背包编号。版本不同不得预测或提交换装。
    UPROPERTY(Replicated)
    int32 ItemCatalogVersion = 0;
};
