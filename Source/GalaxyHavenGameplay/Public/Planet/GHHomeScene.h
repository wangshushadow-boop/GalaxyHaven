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
namespace GH::Building { struct FPiece; }
namespace GH::Building::Wall { struct FBoxPart; }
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
    DECLARE_MULTICAST_DELEGATE_OneParam(FTerrainEdited, const TSet<FIntVector>&);
    FTerrainEdited OnTerrainEdited;
    AGHPlanetCharacter* Land(APlayerController& Player);
    const auto& GetRocks() const { return Rocks; }

    // 游戏线程通知可选的客户端表现层。无订阅者时仍会完整创建碰撞。
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FSurfaceBuilt, UDynamicMeshComponent&, UE::Geometry::FDynamicMesh3&, FIntVector);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FBuildingAdded, UGHBuildingBox&, const GH::Building::FPiece&);
    FSurfaceBuilt OnSurfaceBuilt;
    FBuildingAdded OnBuildingAdded;
    DECLARE_MULTICAST_DELEGATE_OneParam(FDebrisAdded, AGHBuildingDebris&);
    FDebrisAdded OnDebrisAdded;
    AGHBuildingDebris* FindDebris(int32 GroupId) const;

private:
    friend class AGHGalaxyGameState;
    friend class AGHBuildingDebris;
    friend class AGHFallenRock;
    friend class UGHBuildingBox;
    GH::Building::FImpactQueue Impacts;
    friend class AGHPlanetCharacter;
    friend class FGHBuildAuthority;
    friend class UGHBlueprintComponent;
    UGHBuildingBox* MakeStaticBox(const FTransform& Pose, const GH::Building::Wall::FBoxPart& Shape,
        UGHBuildingBox* Parent, bool bEnabled);
    bool CommitConstruction(TArray<GH::Building::FPiece>& Added, TFunctionRef<bool()> Charge,
        TConstArrayView<int32> Retired = {}, TConstArrayView<GH::Building::FPiece> Regrouped = {});
#if WITH_DEV_AUTOMATION_TESTS
    friend class FGHHomeSceneTest;
    friend class FGHHouseSceneTest;
    int32 FailBlueprintPart = INDEX_NONE;
#endif
    friend class UGHTerrainSync;
    friend class FGHHomeTest;
    friend class FGHBuildTest;
    void Start(AGHGalaxyGameState& OwnerState);
    void InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built);
    void RefreshTerrain(const TArray<FIntVector>& Dirty);
    void SyncBuildings(int32 FirstStaged = MAX_int32);
    void RemoveBuilding(UGHBuildingBox& Box);
    void RefreshBlock(const GH::Building::FPiece& Old, GH::Building::FPiece& Next);
    TMap<int32,TSet<int32>> ChangedBoxes;
    void SyncDebris();
    bool RestoreDebris();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    TWeakObjectPtr<AGHGalaxyGameState> State;
    TMap<FIntVector, TWeakObjectPtr<UDynamicMeshComponent>> Chunks;
    TArray<TWeakObjectPtr<AGHFallenRock>> Rocks;
    TMap<int32, TWeakObjectPtr<AGHBuildingDebris>> Debris;
    TMap<TWeakObjectPtr<AGHPlanetCharacter>, TWeakObjectPtr<APawn>> PreviousPawns;
    uint32 SurfaceCRC = 0;
    bool bLoading = true;
    bool bReady = false;
};
