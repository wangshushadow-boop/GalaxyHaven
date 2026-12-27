#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Building/GHBuildingImpact.h"
#include "GHHomeScene.generated.h"

class AGHGalaxyGameState;
class AGHPlanetCharacter;
class AGHFallenRock;
class AGHBuildingDebris;
class UGHBuildingBox;
class UDynamicMeshComponent;
class UCapsuleComponent;
namespace GH::Building { struct FPiece; }
namespace UE::Geometry { class FDynamicMesh3; }
namespace GH::Planet
{
    struct FChunkMesh;
    // 在 Entry 空场景中避开默认出生点，坐标单位为厘米。
    inline const FVector HomeCenter(0, 0, 100000);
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
    uint32 GetSurfaceCRC() const { return SurfaceCRC; }
    DECLARE_MULTICAST_DELEGATE_TwoParams(FTerrainEdited, const TSet<FIntVector>&, TConstArrayView<int32>);
    FTerrainEdited OnTerrainEdited;
    FSimpleMulticastDelegate OnVegetationChanged;
    int32 TreeId(const UPrimitiveComponent* Body) const;
    AGHPlanetCharacter* Land(APlayerController& Player);
    const auto& GetRocks() const { return Rocks; }

    // 游戏线程通知可选的客户端表现层。无订阅者时仍会完整创建碰撞。
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FSurfaceBuilt, UDynamicMeshComponent&, UE::Geometry::FDynamicMesh3&, FIntVector);
    // 整笔碰撞就绪后同步一次。下标指向当前现场，空表表示全量同步。
    DECLARE_DELEGATE_TwoParams(FBuildingsChanged, TConstArrayView<GH::Building::FPiece>, TConstArrayView<int32>);
    FSurfaceBuilt OnSurfaceBuilt;
    FBuildingsChanged OnBuildingsChanged;
    DECLARE_MULTICAST_DELEGATE_OneParam(FDebrisAdded, AGHBuildingDebris&);
    FDebrisAdded OnDebrisAdded;
    AGHBuildingDebris* FindDebris(int32 GroupId) const;

private:
    friend class UGHBuildingState;
    friend class UGHHomeState;
    friend class AGHBuildingDebris;
    friend class UGHBuildingBox;
    GH::Building::FImpactQueue Impacts;
    UGHBuildingBox* MakeStockBody(const GH::Building::FPiece& Part);
    void FailBuildingCollision();
    void ActivateBuilding(UGHBuildingBox& Root, int32 Index);
#if WITH_DEV_AUTOMATION_TESTS
    friend class FGHHomeSceneTest;
    friend class FGHSurfacePathTest;
    friend class FGHHouseSceneTest;
    int32 FailBlueprintPart = INDEX_NONE;
#endif
    friend class UGHTerrainSync;
    friend class FGHHomeTest;
    void Start(AGHGalaxyGameState& OwnerState, bool bReopen);
    void InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built);
    bool SpawnRocks(int32 Count, TArray<AGHFallenRock*>& Spawned);
    void ReleaseRocks(TConstArrayView<AGHFallenRock*> Spawned);
    void RefreshTerrain(const TArray<FIntVector>& Dirty);
    void SyncTrees();
    TArray<int32> UnsupportedTrees(const TSet<FIntVector>& Points) const;
    void RemoveBuilding(UGHBuildingBox& Box);
    void SyncDebris(const TSet<int32>* Groups = nullptr);
    void RefreshFloors();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    TWeakObjectPtr<AGHGalaxyGameState> State;
    TMap<FIntVector, TWeakObjectPtr<UDynamicMeshComponent>> Chunks;
    TMap<int32, TWeakObjectPtr<UCapsuleComponent>> Trunks;
    TArray<TWeakObjectPtr<AGHFallenRock>> Rocks;
    TMap<int32, TWeakObjectPtr<AGHBuildingDebris>> Debris;
    TMap<TWeakObjectPtr<AGHPlanetCharacter>, TWeakObjectPtr<APawn>> PreviousPawns;
    uint32 SurfaceCRC = 0;
    bool bLoading = true;
    bool bReady = false;
};
