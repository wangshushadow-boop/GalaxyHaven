#pragma once

#include "Components/ActorComponent.h"
#include "GHPlanetWater.generated.h"

class AGHHomeScene;
class UMaterialInterface;

namespace GH::Planet
{
    class FHomeTerrain;
    struct FWaterView;
}

// 同一个现场只维护一层无碰撞水面，近景与轨道视图共用。
UCLASS(Transient)
class UGHPlanetWater final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHPlanetWater();
    static void Attach(AGHHomeScene& Scene, TSharedRef<const GH::Planet::FHomeTerrain> Field);

private:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;
    void TerrainInvalidated(TConstArrayView<FIntVector> Keys);
    TSharedPtr<GH::Planet::FWaterView> View;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> WaterMaterial;
};
