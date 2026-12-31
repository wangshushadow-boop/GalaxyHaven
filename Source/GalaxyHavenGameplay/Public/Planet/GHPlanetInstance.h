#pragma once

#include "Components/ActorComponent.h"
#include "Galaxy/GHGalaxyChart.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetFrame.h"
#include "GHPlanetInstance.generated.h"

class UGHRegionPresence;
class AGHHomeScene;
class AGHFallenRock;
class AGHFieldStation;
enum class EGHStationSite : uint8;
class UGHBuildingState;
namespace GH::Planet { struct FTerrainUpdate; }

// 本局星球实例。地形、树木和建筑独立于当前安装的场景和玩家连接。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHPlanetInstance : public UActorComponent
{
    GENERATED_BODY()

public:
    const GH::Planet::FPlanetFrame& Frame() const { return Coordinates; }
    UGHBuildingState& Structures() const { return *BuildingState; }
    bool IsSolidAt(FVector WorldCm) const { return HomeTerrain && HomeTerrain->IsSolid(Coordinates.ToLocal(WorldCm)); }
    const TOptional<FGHChartPlanet>& Node() const { return ActiveNode; }
    TSharedPtr<const GH::Planet::FHomeTerrain> Terrain() const { return HomeTerrain; }
    EGHPlanetRole Role() const { return SiteRole; }
    const FGHStreamingRadii& Radii() const { return StreamingRadii; }
    int32 Revision() const { return TerrainRevision; }
    uint32 LocalCoverage() const;
    const FText& Error() const { return HomeError; }
    void Fail(const FText& Reason) { HomeError = Reason; RefreshRegions({}); }
    FSimpleMulticastDelegate OnGenerated;

    void Initialize(const FGHGalaxyChart& Chart, TSharedPtr<GH::Planet::FHomeTerrain> Field);
    AGHHomeScene* Scene() const;
    AGHHomeScene* Open();
    void Close();
    bool SerializeChanges(FArchive& Ar);
    // 同一世界共享一次已提交修订。设施和刚体没有自己的地表修订，单独标记。
    void MarkChanged() { bChanged = true; }
    void MarkMotion() { bMoved = true; }
    bool NeedsSave(bool bLeaving) const;
    void MarkSaved();
    // 仅允许跳过能证明与本次操作无交集的变更。
    bool IsCurrentSite(int32 Terrain, int32 Building, const FBox& Area) const;
    TArray<FIntVector> CommitBrush(const GH::Planet::FBrushPlan& Plan, TFunctionRef<bool()> Charge, FText* Feedback = nullptr);
    bool ChipRock(AGHFallenRock& Rock, FVector Point, double Radius, TFunctionRef<bool()> Authorized);
    bool ChopTree(int32 TreeId, TFunctionRef<bool()> Charge);
    // 新块自带基线。只有仍在覆盖范围内且发生变化的旧块才需要显式列出。
    void CollectTerrain(const TSet<FIntVector>& Coverage, const TSet<FIntVector>& Previous, int32 Base,
        TArray<FIntVector>& Replaced, TSet<FIntVector>& Points, TArray<int32>& RemovedTrees) const;
    TSharedPtr<GH::Planet::FTerrainUpdate> PrepareTerrain(const TSet<FIntVector>& Coverage, const TSet<FIntVector>& Previous,
        TConstArrayView<FIntVector> Replaced, const TMap<FIntVector, float>& Values,
        const TMap<FIntVector, GH::Inventory::EResource>& Fills, TConstArrayView<int32> RemovedTrees,
        int32 Base, int32 Revision) const;
    void ApplyTerrain(GH::Planet::FTerrainUpdate& Next);

private:
    friend class AGHHomeScene;
    friend class UGHBuildingState;
    friend class FGHHomeTest;
    friend class FGHHomeSceneTest;
    friend class FGHSurfacePathTest;
    friend class FGHWildPopulationTest;
    friend class AGHGalaxyGameState;
    friend class AGHFieldStation;
    TMap<EGHStationSite, TWeakObjectPtr<AGHFieldStation>> Stations;
    friend class UGHRegionPresence;
    TMultiMap<FIntVector, TWeakObjectPtr<UGHRegionPresence>> RegionObservers;
    void RefreshRegions(TConstArrayView<FIntVector> Keys);
    UPROPERTY() TObjectPtr<UGHBuildingState> BuildingState;
    GH::Planet::FPlanetFrame Coordinates;
    EGHPlanetRole SiteRole = EGHPlanetRole::Hub;
    FGHStreamingRadii StreamingRadii;
    TOptional<FGHChartPlanet> ActiveNode;
    TSharedPtr<GH::Planet::FHomeTerrain> HomeTerrain;
    TWeakObjectPtr<AGHHomeScene> HomeScene;
    // 已结算但地表安装失败时，重开后用最终地表补查同一份天然树表。
    TArray<int32> PendingRoots;
    TArray<int32> FinishRoots(AGHHomeScene& Scene);
    void RecordTrees(TConstArrayView<int32> TreeIds);
    struct FGroundChunk
    {
        int32 Revision = 0;
        TArray<int32> RemovedTrees;
    };
    TMap<FIntVector, FGroundChunk> GroundChunks;
    UGHBuildingState* EditableStructures() const;
    // 每次修订只保留一份保守包围盒。超出窗口或范围未知时，必须等到最新版本。
    struct FSiteHistory
    {
        static constexpr int32 Capacity = 64;
        TArray<FBox> Changes;
        void Record(int32 Revision, const FBox& Bounds);
        bool Unchanged(int32 From, int32 Current, const FBox& Area) const;
    };
    FSiteHistory GroundHistory, StructureHistory;
    void RecordGroundChange(TConstArrayView<FIntVector> Dirty, TConstArrayView<int32> TreeIds);
    void LogUpdate(const TCHAR* Operation, double Start, int32 Chunks, int32 Samples, int32 Trees) const;
    bool bOpenedBefore = false;
    int32 TerrainRevision = 0;
    int32 SavedTerrain = 0, SavedBuildings = 0;
    bool bChanged = false, bMoved = false;
    double NextMotionSave = 0.;
    FText HomeError;
};
