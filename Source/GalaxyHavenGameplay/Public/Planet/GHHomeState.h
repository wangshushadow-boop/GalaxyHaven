#pragma once

#include "Components/ActorComponent.h"
#include "Galaxy/GHGalaxyChart.h"
#include "Planet/GHHomeTerrain.h"
#include "GHHomeState.generated.h"

class AGHHomeScene;
class AGHFallenRock;
class UGHBuildingState;

// 持久到世界结束的地形与初始校验值。可卸载的网格和碰撞由 HomeScene 管理。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHHomeState : public UActorComponent
{
    GENERATED_BODY()

public:
    const TOptional<FGHChartPlanet>& Planet() const { return LocalHome; }
    TSharedPtr<const GH::Planet::FHomeTerrain> Terrain() const { return HomeTerrain; }
    int32 Revision() const { return TerrainRevision; }
    const FText& Error() const { return HomeError; }
    void Fail(const FText& Reason) { HomeError = Reason; }
    FSimpleMulticastDelegate OnGenerated;

    void Initialize(const FGHGalaxyChart& Chart);
    AGHHomeScene* Scene() const;
    AGHHomeScene* Open();
    void Close();
    // 仅允许跳过能证明与本次操作无交集的变更。
    bool IsCurrentSite(int32 Terrain, int32 Building, const FBox& Area) const;
    TArray<FIntVector> CommitBrush(const GH::Planet::FBrushPlan& Plan, TFunctionRef<bool()> Charge, FText* Feedback = nullptr);
    bool ChipRock(AGHFallenRock& Rock, FVector Point, double Radius);
    bool ChopTree(int32 TreeId, TFunctionRef<bool()> Charge);
    bool CanApplyTerrain(TConstArrayView<int32> RemovedTrees, int32 Base, int32 Revision) const;
    bool ApplyTerrain(const TMap<FIntVector, float>& Values,
        const TMap<FIntVector, GH::Inventory::EResource>& Fills, TConstArrayView<int32> RemovedTrees,
        int32 Base, int32 Revision);

private:
    friend class AGHHomeScene;
    friend class UGHBuildingState;
    friend class FGHHomeTest;
    friend class FGHHomeSceneTest;
    friend class FGHSurfacePathTest;
    friend class FGHWildPopulationTest;
    TOptional<FGHChartPlanet> LocalHome;
    TSharedPtr<GH::Planet::FHomeTerrain> HomeTerrain;
    TWeakObjectPtr<AGHHomeScene> HomeScene;
    // 已结算但地表安装失败时，重开后用最终地表补查同一份天然树表。
    TArray<int32> PendingRoots;
    TArray<int32> FinishRoots(AGHHomeScene& Scene);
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
    bool bOpenedBefore = false;
    int32 TerrainRevision = 0;
    FText HomeError;
};
