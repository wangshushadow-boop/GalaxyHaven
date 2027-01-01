#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Building/GHBuildingImpact.h"
#include "Planet/GHPlanetFrame.h"
#include "GHHomeScene.generated.h"

class AGHGalaxyGameState;
class AGHPlanetCharacter;
class AGHFallenRock;
class AGHBuildingDebris;
class UGHBuildingBox;
class UDynamicMeshComponent;
class UCapsuleComponent;
struct FCollisionQueryParams;
namespace GH::Building { struct FPiece; }
namespace UE::Geometry { class FDynamicMesh3; }
namespace GH::Planet
{
    struct FChunkMesh;
    struct FChunkStreaming;
    class FChunkDemand;
    inline constexpr double LandingRadiusM = 48., LandingMinUp = .95, GroundClearanceCm = 12.;
    // 资源星只探测保护区内的台地，避免把保护区上方的填土当成落点。
    inline constexpr double PlateauProbeM = 3.;

    GALAXYHAVENGAMEPLAY_API bool IsGroundHit(const FHitResult& Hit, FVector Up, double MinUp);
    GALAXYHAVENGAMEPLAY_API bool TraceGround(const UWorld& World, FHitResult& Hit, FVector Start, FVector End,
        const FCollisionQueryParams& Query, FVector Up, double MinUp);
    bool CapsuleFits(const UWorld& World, const UCapsuleComponent& Capsule, FVector Center, FQuat Rotation,
        const FCollisionQueryParams& Query);

    // 输入星心局部米坐标，返回逐米采样的玩家中心世界厘米坐标。任一段不通则整条为空。
    GALAXYHAVENGAMEPLAY_API TArray<FVector> SampleWalkablePath(const UWorld& World, TConstArrayView<FVector> PathM,
        const AGHPlanetCharacter* Walker = nullptr);
}

// 一次家园访问的物理场景。地形、建筑和刚体快照由 GameState 跨访问保存。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHHomeScene : public AActor
{
    GENERATED_BODY()
public:
    AGHHomeScene();
    virtual void Tick(float DeltaSeconds) override;
    bool IsReady() const { return bReady; }
    bool IsLoading() const { return bLoading; }
    uint32 PlateauCRC() const { return InitialPlateauCRC; }
    bool SetLandingRegion(APlayerController& Player, int32 RegionId, FVector FocusCm);
    void ReleaseLandingRegion(APlayerController& Player);
    bool LandingCovered(const APlayerController& Player, const TSet<FIntVector>& Keys) const;
    bool NetworkRange(const APlayerController& Player, const TSet<FIntVector>& Previous,
        const TMap<FIntVector, double>& Targets, TSet<FIntVector>& OutKeys, TSet<int32>& OutGroups, TArray<uint32>& OutRocks) const;
    void SyncContacts();
    bool LandingDigest(const APlayerController& Player, int32 RegionId, bool bNatural, uint32& OutCRC) const;
    // 只在完整走廊的碰撞已安装时放行。未就绪的区域自动加入下一批必需块。
    bool EnsureMovement(FVector FromCm, FVector ToCm, double MarginCm);
    bool EnsureSight(FVector Start, FVector End, double MarginCm);
    bool EnsureArea(const FBox& WorldBounds, double MarginCm);
    // 仅判断本端是否需要实体。物理查询仍须通过 EnsureArea 检查整个范围。
    bool WantsCollision(const FBox& WorldBounds) const;
    // 仅按真实玩家位置判断。施工、落点和 AI 的临时保留不会反过来唤醒野怪。
    bool HasObserver(FVector PointCm, bool bRetain) const;
    // 树槽下标。空表表示开场或整批快照。
    DECLARE_MULTICAST_DELEGATE_OneParam(FTreeSlotsChanged, TConstArrayView<int32>);
    FTreeSlotsChanged OnTreeSlotsChanged;
    int32 TreeId(const UPrimitiveComponent* Body) const;
    bool IsTreeActive(int32 Id) const;
    const auto& GetRocks() const { return Rocks; }

    // 游戏线程通知可选的客户端表现层。无订阅者时仍会完整创建碰撞。
    // 已安装集包含确认空块。先通知新增和即将回收的键，显示层可在移除地表前补回远景。
    TSet<FIntVector> InstalledTerrainKeys() const;
    DECLARE_MULTICAST_DELEGATE_TwoParams(FTerrainCoverage, TConstArrayView<FIntVector>, TConstArrayView<FIntVector>);
    FTerrainCoverage OnTerrainCoverage;
    DECLARE_MULTICAST_DELEGATE_OneParam(FTerrainInvalidated, TConstArrayView<FIntVector>);
    FTerrainInvalidated OnTerrainInvalidated;
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FSurfaceBuilt, UDynamicMeshComponent&, UE::Geometry::FDynamicMesh3&, FIntVector);
    // 整笔碰撞就绪后同步一次。下标指向当前现场，空表表示全量同步。
    DECLARE_DELEGATE_TwoParams(FBuildingsChanged, TConstArrayView<GH::Building::FPiece>, TConstArrayView<int32>);
    FSurfaceBuilt OnSurfaceBuilt;
    DECLARE_MULTICAST_DELEGATE_TwoParams(FSurfaceRemoved, FIntVector, UDynamicMeshComponent&);
    FSurfaceRemoved OnSurfaceRemoved;
    FBuildingsChanged OnBuildingsChanged;
    DECLARE_MULTICAST_DELEGATE_OneParam(FDebrisAdded, AGHBuildingDebris&);
    FDebrisAdded OnDebrisAdded;
    AGHBuildingDebris* FindDebris(int32 GroupId) const;

private:
    friend class UGHBuildingState;
    friend class UGHPlanetInstance;
    friend class UGHRegionPresence;
    friend class AGHBuildingDebris;
    friend class UGHBuildingBox;
    friend class UGHWinchComponent;
    friend class FGHPlayerAuthority;
    AGHPlanetCharacter* Land(APlayerController& Player);
    bool bStepStructures = false;
    GH::Building::FImpactQueue Impacts;
    UGHBuildingBox* MakeStockBody(const GH::Building::FPiece& Part);
    void FailBuildingCollision();
    void ActivateBuilding(UGHBuildingBox& Root, int32 Index);
#if WITH_DEV_AUTOMATION_TESTS
    friend class FGHHomeSceneTest;
    friend struct FGHBuildingFireTest;
    friend class FGHSurfacePathTest;
    friend class FGHWildPopulationTest;
    friend class FGHHouseSceneTest;
    int32 FailBlueprintPart = INDEX_NONE;
    double NextPerfSample = 0.;
#endif
    void Start(AGHGalaxyGameState& OwnerState, bool bReopen);
    void TickStreaming();
    void StepStructures(float DeltaSeconds);
    bool UpdateDemand();
    void FailStreaming();
    void FinishStart(uint32 MeshCRC, int32 Surfaces, double StartTime, double InstallMs, bool bReopen);
    void InvalidateChunks(TConstArrayView<FIntVector> Dirty);
    bool RequireEdit(TConstArrayView<FIntVector> Keys);
    bool PinChunk(FIntVector Key, double Until);
    bool TerrainInstalled(FIntVector Key) const;
    bool ChunkInstalled(FIntVector Key) const;
    void SyncActiveChunks();
    bool RestoreContacts(GH::Planet::FChunkDemand& Demand) const;
    bool KeepRigidBodies(GH::Planet::FChunkDemand& Demand);
    bool TrackContact(const AActor& Actor, GH::Planet::FChunkDemand* Demand = nullptr);
    void CollectContacts(TSet<FIntVector>& Keys, TSet<int32>& Groups, TArray<uint32>& RocksInRange) const;
    void RecordInstalled(const GH::Planet::FChunkMesh& Chunk);
    TOptional<FVector> LandingCenter(const APlayerController& Player) const;
    bool LandingCollision(const TSet<FIntVector>& Keys, const TSet<int32>& Groups, uint32& CRC) const;
    bool InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built);
    bool SpawnRocks(int32 Count, TArray<AGHFallenRock*>& Spawned, TFunctionRef<bool()> Commit);
    void ReleaseRocks(TConstArrayView<AGHFallenRock*> Spawned);
    void RefreshTerrain(const TArray<FIntVector>& Dirty);
    bool SyncTrees(TConstArrayView<FIntVector> ChangedKeys = {}, TConstArrayView<int32> Restored = {});
    void RemoveTrees(TConstArrayView<int32> Ids);
    bool PrepareTrees(const TMap<FIntVector, float>& Samples, TArray<int32>& Roots);
    TArray<int32> UnsupportedTrees(TConstArrayView<int32> Roots) const;
    void RemoveBuilding(UGHBuildingBox& Box);
    void SyncDebris(const TSet<int32>* Groups = nullptr);
    void RefreshFloors();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    TWeakObjectPtr<AGHGalaxyGameState> State;
    TMap<FIntVector, TWeakObjectPtr<UDynamicMeshComponent>> Chunks;
    TSet<FIntVector> ActiveChunks;
    TMap<FIntVector, TArray<int32>> TreeSlots;
    TMap<int32, TWeakObjectPtr<UCapsuleComponent>> Trunks;
    TArray<TWeakObjectPtr<AGHFallenRock>> Rocks;
    TMap<int32, TWeakObjectPtr<AGHBuildingDebris>> Debris;
    // 复用专服接触区预测建立索引。每个连接只查询订阅块命中的刚体。
    struct FContactRegion
    {
        TWeakObjectPtr<const AActor> Actor;
        TArray<FIntVector> Keys;
    };
    TArray<FContactRegion> Contacts;
    TMap<FIntVector, TArray<int32>> ContactsByKey;
    TSet<TWeakObjectPtr<AGHPlanetCharacter>> LandedPlayers;
    TSharedPtr<GH::Planet::FChunkStreaming> Streaming;
    uint32 InitialPlateauCRC = 0;
    bool bLoading = true;
    bool bReady = false;
};
