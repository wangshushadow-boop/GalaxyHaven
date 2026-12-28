#pragma once

#include "Components/ActorComponent.h"
#include "GHDistantPlanet.generated.h"

class AGHHomeScene;
class UDynamicMeshComponent;
class UMaterialInterface;
namespace GH::Planet { class FHomeTerrain; struct FDistantView; }

// 由客户端场景持有，进出星图复用同一份球面。镜头只提供观察点。
UCLASS(Transient)
class UGHDistantPlanet final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHDistantPlanet();
    static UGHDistantPlanet* Attach(AGHHomeScene& Scene, TSharedRef<const GH::Planet::FHomeTerrain> Terrain,
        UMaterialInterface* Material);
    void SetOrbitEye(TOptional<FVector> EyeCm) { OrbitEye = EyeCm; }
    bool IsReady() const;

private:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;
    void CoverageChanged(TConstArrayView<FIntVector> Added, TConstArrayView<FIntVector> Removed);
    void SurfaceRemoved(FIntVector Key, UDynamicMeshComponent& Surface);
    void TerrainInvalidated(TConstArrayView<FIntVector> Keys);
    TOptional<FVector> OrbitEye;
    TSharedPtr<GH::Planet::FDistantView> View;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Colors;
};
