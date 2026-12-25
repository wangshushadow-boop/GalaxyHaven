#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildingImpact.h"
#include "Journey/GHJourneyCatalog.h"
#include "Journey/GHQuestCatalog.h"
#include "Abilities/GHSkillCatalog.h"
#include "Building/GHWallCatalog.h"
#include "Debug/GHDebug.h"
#include "Settings/GHRuleDefaults.h"
#include "GHGalaxyGameState.generated.h"

class AGHHomeScene;
namespace GH::Planet { class FHomeTerrain; }
namespace GH::Building { enum class EApply : uint8; }

// 每块 8×8，按行从低位开始。1 表示该格归本记录的片段，0 表示该片不再占用它。
USTRUCT()
struct FGHWallBlock
{
    GENERATED_BODY()

    UPROPERTY()
    uint8 Index = 0;

    UPROPERTY()
    uint64 Solid = 0;
};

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
    uint8 Slot = 0;

    UPROPERTY()
    int32 Level = 0;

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

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

    UPROPERTY()
    FIntPoint Offset = FIntPoint::ZeroValue;

    UPROPERTY()
    FTransform Floor;

    UPROPERTY()
    FIntPoint GridCell = FIntPoint::ZeroValue;

    UPROPERTY()
    double FoundationDepth = 0;

    UPROPERTY()
    uint16 Contacts = 0;

    UPROPERTY()
    bool bRemoved = false;

    UPROPERTY()
    int32 GroupId = 0;

    UPROPERTY()
    int32 WallId = 0;

    UPROPERTY()
    bool bStone = false;

    UPROPERTY()
    EGHWallSurface Surface = EGHWallSurface::Stone;

    UPROPERTY()
    int32 WallDefinitionId = 0;

    UPROPERTY()
    bool bLeftStairs = false;

    UPROPERTY()
    bool bDoorFrame = false;

    // 完整格表只留在本地。网络传输最终块值，归属由本条 Id、WallId 和 GroupId 指定。
    UPROPERTY(NotReplicated)
    TArray<uint8> Cells;

    UPROPERTY()
    TArray<FGHWallDamage> WallDamage;

    UPROPERTY()
    uint64 WallCoverCuts = 0;

    UPROPERTY()
    FGHDrillShape Drill;

    UPROPERTY()
    TArray<FGHWallBlock> Blocks;

    UPROPERTY()
    uint32 ShapeCRC = 0;

    // 三维积木的最终材料字。旧墙继续使用 Blocks 位图。
    UPROPERTY()
    TArray<uint32> BlockWords;

    UPROPERTY()
    TArray<int32> BrokenSupports;

    UPROPERTY()
    TArray<int32> AssemblyPath;

    UPROPERTY()
    uint8 JointDamageA = 0;

    UPROPERTY()
    uint8 JointDamageB = 0;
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

    UPROPERTY()
    uint32 WallMaterialHash = 0;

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
    const FGHWallCatalog& GetWallCatalog() const { return WallCatalog; }
    const FGHQuestCatalog& GetQuestCatalog() const { return QuestCatalog; }
    int32 GetItemCatalogVersion() const { return ItemCatalogVersion; }
    const TOptional<FGHChartPlanet>& GetLocalHome() const { return LocalHome; }
    TSharedPtr<const GH::Planet::FHomeTerrain> GetHomeTerrain() const { return HomeTerrain; }
    const TArray<GH::Building::FPiece>& GetHomePieces() const { return HomePieces; }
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
    bool BreakJoint(int32 UpperId, int32 LowerId);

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
    // 只存静态受损格。外层键为地基 ID，片段拆分、合并不改变格号。
    TMap<int32, TMap<int64, int32>> BlockDamage;
    int32 TerrainRevision = 0;

    // 服务端和客户端分别维护已提交的记录。网络只通过所属控制器发送快照或连续增量。
    TArray<FGHPlacedPart> Buildings;
    friend class UGHBuildingSync;
    static constexpr int32 HistorySize = 32;
    TArray<FGHPlacedPart> BuildHistory[HistorySize];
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
#if WITH_DEV_AUTOMATION_TESTS
    bool bInjectedFootingFailure = false;
#endif
    void RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty);
    friend class UGHBuildingBox;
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

    bool Dismantle(const GH::Building::FPiece& Target);
    bool ResolveSupports(TArray<GH::Building::FPiece>& Pending, TArray<int32> Changed,
        TConstArrayView<GH::Building::FImpact> Impacts = {}, const FVector* BlastCenter = nullptr,
        TFunctionRef<bool()> CommitCost = [] { return true; }, TConstArrayView<int32> LocalToWorld = {});
    friend class FGHHomeTest;
    friend class FGHHomeSceneTest;
    friend class FGHHouseSceneTest;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FGHStructureLossTest;
    bool bFailDebrisSpawn = false;
#endif
    friend class FGHBuildTest;
    friend class FGHDebugStructureTest;
    TSharedPtr<GH::Planet::FHomeTerrain> HomeTerrain;
    TArray<GH::Building::FPiece> HomePieces;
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
    FGHWallCatalog WallCatalog;
    UPROPERTY(Replicated)
    FGHQuestCatalog QuestCatalog;
    // 两端以同一份物品和资源配置解释背包编号。版本不同不得预测或提交换装。
    UPROPERTY(Replicated)
    int32 ItemCatalogVersion = 0;
};
