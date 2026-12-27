#pragma once

#include "Components/ActorComponent.h"
#include "Galaxy/GHGalaxyChart.h"
#include "Planet/GHHomeTerrain.h"
#include "GHHomeState.generated.h"

class AGHHomeScene;
class AGHFallenRock;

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
    uint32 SurfaceBaseline(uint32 Generated);
    TArray<FIntVector> CommitBrush(const GH::Planet::FBrushPlan& Plan, TFunctionRef<bool()> Charge);
    bool ChipRock(AGHFallenRock& Rock, FVector Point, double Radius);
    bool ChopTree(int32 TreeId, TFunctionRef<bool()> Charge);
    bool ApplyTerrain(const TMap<FIntVector, float>& Values,
        const TMap<FIntVector, GH::Inventory::EResource>& Fills, TConstArrayView<int32> RemovedTrees,
        int32 Base, int32 Revision);

private:
    friend class FGHHomeTest;
    friend class FGHHomeSceneTest;
    friend class FGHSurfacePathTest;
    TOptional<FGHChartPlanet> LocalHome;
    TSharedPtr<GH::Planet::FHomeTerrain> HomeTerrain;
    TWeakObjectPtr<AGHHomeScene> HomeScene;
    TOptional<uint32> InitialSurfaceCRC;
    int32 TerrainRevision = 0;
    FText HomeError;
};
