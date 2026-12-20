#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GHFallenRock.generated.h"

namespace GH::Planet { struct FFallenRock; class FHomeTerrain; }
class AGHHomeScene;

// 服务端决定脱落的采样点并模拟岩块，客户端仅据此构建形状和接收运动。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHFallenRock : public AActor
{
    GENERATED_BODY()
public:
    AGHFallenRock();
    void Start(TSharedRef<const GH::Planet::FFallenRock> Source);
    bool Chip(AGHHomeScene& Scene, GH::Planet::FHomeTerrain& Terrain, FVector Point, double Radius);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    const GH::Planet::FFallenRock* GetRock() const { return Rock.Get(); }
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    TSharedPtr<const GH::Planet::FFallenRock> Rock;
    void BuildShape();

    UPROPERTY(ReplicatedUsing=OnRep_Cells)
    TArray<FIntVector> Cells;

    UFUNCTION()
    void OnRep_Cells();
};
