#pragma once

#include "Components/ActorComponent.h"
#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildingImpact.h"
#include "Combat/GHArrowEffect.h"
#include "GHBuildingState.generated.h"

class AGHHomeScene;
class AGHBuildingDebris;
namespace GH::Building
{
    enum class EApply : uint8;
    struct FBuildingBatch;
    struct FInbox;
    struct FPageResult;
    struct FBuildingCommit;
    class FBuildingGrid;
    struct FJointCache;

    // 建造状态只接收本次要安装的变化，预览提示和库存计划留在调用方。
    struct FConstructionEdit
    {
        TArray<FPiece> Added{}; // 新件随计划移交暂存区，旧件仍借用至提交结束。
        TConstArrayView<FPiece> Updated{};
        TConstArrayView<FPiece> Kept{};
        TConstArrayView<int32> Retired{};
        int32 FragmentSourceId = 0; // 截短分片时，Added 继承此件的接头和附着点。
    };
}

// 快照独立持有发布时的构件状态，网络格式由建造分页协议定义。
struct FGHPlacedPart : GH::Building::FPieceState
{
    int32 Revision = 0;

    // 仅在传输中使用。离开订阅区只传编号，不能伪装成拆除记录。
    bool IsRelease() const { return Id > 0 && Kind == GH::Building::EPart::None && Revision == 0; }
};

// 世界级构件、空间索引和共享历史。每条连接的游标、分包和确认由控制器的同步组件维护。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHBuildingState : public UActorComponent
{
    GENERATED_BODY()

public:
    const TArray<GH::Building::FPiece>& Pieces() const { return HomePieces; }
    // 命中盒必须仍属于当前构件。固定件还要求没有脱落。
    const GH::Building::FPiece* Resolve(const UGHBuildingBox* Box, bool bFixed = true) const;
    GH::Building::FJointCache& Joints() const;
    const GH::Building::FBuildingGrid* Grid() const;
    FString CheckRules(TOptional<GH::Building::FLoadRules> NewRules, bool bChangeWood, bool bChangeStone) const;
    int32 Revision() const { return BuildRevision; }
    bool IsReady() const { return BuildRevision >= 0 && !bWaitingForBuildings; }
    void AwaitSnapshot() { BuildRevision = INDEX_NONE; }
    double BlastRadius() const;
    void CloseScene(const AGHHomeScene& Scene);
    GH::Building::EPlacement CutDebris(AGHBuildingDebris& Group, int32 TargetPiece, const GH::Building::FOpening& Cut, TFunctionRef<bool()> Authorized);
    GH::Building::EPlacement BreakJoint(int32 UpperId, int32 LowerId, int32 JointIndex, TFunctionRef<bool()> Authorized);
    GH::Building::EPlacement Dismantle(const GH::Building::FPiece& Target, TFunctionRef<bool()> CommitCost);
    GH::Building::EPlacement CommitConstruction(GH::Building::FConstructionEdit Edit, TFunctionRef<bool()> Charge);
    GH::Building::EPlacement Blast(FVector Center, TFunctionRef<bool()> Authorized);
    GH::Building::EPlacement HitModules(int32 Index, FVector Point, int32 Power, double Radius, TFunctionRef<bool()> Authorized);
    void Ignite(const FHitResult& Hit, const FGHArrowSource& Shooter, const FGHArrowEffect& Effect);
    void AdvanceBurns(const FGHArrowSource* Ending = nullptr);
    GH::Building::EPlacement CheckOpening(const GH::Building::FOpening& Cut, int32 GroupId) const;
    GH::Building::EPlacement Drill(const UGHBuildingBox* Box, int32 TargetId, const GH::Building::FOpening& Cut, TFunctionRef<bool()> Authorized);
    bool SplitDebris(AGHBuildingDebris& Source, double Speed, FVector LocalPoint);
    int32 ApplyImpacts(TArray<GH::Building::FImpact>& Batch);

    bool RestoreScene(AGHHomeScene& Scene);
    bool FootingsReady() const { return PendingFootings.IsEmpty(); }
    bool PrepareFootings(const TMap<FIntVector, float>& Samples);
    void RefreshFootings(const TArray<FIntVector>& Dirty, const TSet<FIntVector>& Points);
    TConstArrayView<int32> DebrisMembers(int32 GroupId) const;

    using FFragmentSources = TMap<int32,int32>;
    DECLARE_EVENT_ThreeParams(UGHBuildingState, FPartsChanged, const TArray<GH::Building::FPiece>&,
        TConstArrayView<int32>, const FFragmentSources*);
    FPartsChanged OnPartsChanged;
    TSharedPtr<const GH::Building::FBuildingBatch> NextBatch(int32& Base, int32& Revision,
        const TSet<FIntVector>& Keys, const TSet<int32>& Groups, const TSet<int32>& Known);
    GH::Building::FPageResult ReceivePage(GH::Building::FInbox& Inbox, int32 Base, int32 Revision,
        const TArray<uint8>& Packet, TFunctionRef<void()> InstallTerrain, bool bLast);
    bool CheckSceneReady(const TSet<int32>& Groups);
#if WITH_DEV_AUTOMATION_TESTS
    void SkipNextBuildDeltaForTest(bool bAfterAck = false)
    {
        bSkipNextDelta = true;
        bDiscardAfterAck = bAfterAck;
    }
    bool ReplaySkippedBuildDeltaForTest();
    int32 GetBuildRecoveryCount() const { return RecoveryCount; }
#endif

private:
    friend class AGHHomeScene;
    friend class UGHPlanetInstance;
    friend class FGHHomeSceneTest;
    friend class FGHDebugStructureTest;
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FGHBuildingFireTest;
    bool bFailDebrisSpawn = false;
#endif
    AGHHomeScene* ActiveScene() const;
    bool CanMutate() const
    {
        return GetNetMode() == NM_DedicatedServer && GetOwner() && GetOwner()->HasAuthority();
    }
    struct FBurn : FGHArrowStatus
    {
        int32 PieceId = 0;
        TWeakObjectPtr<UGHBuildingBox> Body;
    };
    TArray<FBurn> Burns;
    uint64 BurnSerial = 0;
    int64 LastBurnAdvanceMs = -1;
    FTimerHandle BurnTimer;
    bool CanBurn(const GH::Building::FPiece& Part, const FGHArrowSource& Shooter, int32 Power) const;
    bool bAdvancingBurns = false;
    void WakeBurns();
    void RecheckBurns();
    void Extinguish(int32 PieceId);
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    TArray<GH::Building::FPiece> HomePieces;
    mutable TSharedPtr<GH::Building::FJointCache> JointCache;
    TSet<int32> PendingFootings;
    // 地锚和脱落组可能分居不同区块。重试完成前保留整组接触区，跨空服关闭也不丢失。
    TSet<FIntVector> PendingReleaseChunks;
    FTimerHandle FootingRetryTimer;
    void RetryFootings();
    bool SerializeStructures(FArchive& Ar);
    static TSharedPtr<GH::Building::FMotion> ReadMotion(const AGHHomeScene* Scene, const GH::Building::FPiece& Part);
    TMap<int32, TArray<int32>> DebrisIndices;
    bool SyncActiveBuildings(AGHHomeScene& Scene, TConstArrayView<FIntVector> ChangedKeys);
    bool SyncBuildings(AGHHomeScene& Scene, TConstArrayView<int32> Changed);
    // 地形和建筑共用游戏线程提交标记，防止暂存实体或结算回调重入另一种施工。
    bool bCommitting = false;
    GH::Building::EPlacement PlanOpening(const GH::Building::FOpening& Cut, TConstArrayView<int32> Members,
        GH::Building::FStructureEdit* Edit) const;
    GH::Building::EPlacement CommitFracture(GH::Building::FStructureEdit Edit, TFunctionRef<bool()> Authorized,
        const FVector* Center = nullptr, double Radius = 0.);
    GH::Building::EPlacement ResolveSupports(GH::Building::FStructureEdit Edit,
        TConstArrayView<GH::Building::FImpact> Impacts = {}, const FVector* BlastCenter = nullptr,
        TFunctionRef<bool()> CommitCost = [] { return true; }, TSet<FIntVector>* DeferredChunks = nullptr);
    GH::Building::EPlacement Commit(const GH::Building::FBuildingCommit& Edit, TFunctionRef<bool()> Charge = [] { return true; });

    int32 BuildRevision = 0;
    void RecordDelta(TConstArrayView<int32> Indices);
    // 专服保留整个世界。客户端只保存订阅范围及它引用的完整结构。
    TArray<FGHPlacedPart> Buildings;
    static constexpr int32 HistorySize = 32;
    struct FChunkParts
    {
        int32 Revision = 0;
        TSet<int32> Ids;
    };
    // 每次提交只索引新旧占位，保留被覆盖的旧值供连接按已确认版本差量编码。
    TMap<FIntVector,FChunkParts> BuildChunks;
    TMap<int32,FGHPlacedPart> BuildHistory[HistorySize];
    TSharedPtr<GH::Building::FBuildingGrid> BuildingGrid;
    void UpdateBuildingGrid(TConstArrayView<int32> Changed);
    GH::Building::EApply ReceiveBuildings(int32 Base, int32 Revision, TConstArrayView<FGHPlacedPart> Records,
        TOptional<uint32> CoverageCRC, TFunctionRef<void()> InstallTerrain);
    bool bWaitingForBuildings = false;
#if WITH_DEV_AUTOMATION_TESTS
    bool bSkipNextDelta = false;
    bool bDiscardAfterAck = false;
    int32 RecoveryCount = 0;
    TArray<FGHPlacedPart> SkippedRecords;
#endif
};
