#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Planet/GHContactMotion.h"
#include "GHFallenRock.generated.h"

namespace GH::Planet { struct FFallenRock; }

USTRUCT()
struct FGHRockRelease
{
    GENERATED_BODY()

    UPROPERTY() int32 TerrainRevision = INDEX_NONE;
    UPROPERTY() TArray<FIntVector> Cells;
};

// 服务端决定脱落的采样点并模拟岩块，客户端仅据此构建形状和接收运动。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHFallenRock : public AActor
{
    GENERATED_BODY()
public:
    AGHFallenRock();
    void Start(TSharedRef<const GH::Planet::FFallenRock> Source, int32 TerrainRevision);
    uint32 ShapeCRC() const { return ShapeHash; }
    virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
    virtual void OnRep_ReplicatedMovement() override;
    void TransferMotion(TConstArrayView<TSharedRef<GH::Planet::FFallenRock>> Parts);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    const GH::Planet::FFallenRock* GetRock() const { return Rock.Get(); }
    virtual void Tick(float DeltaSeconds) override;
    void SaveMotion();

private:
    friend class AGHHomeScene;
    GH::Planet::FContactMotion Motion;
    TSharedPtr<const GH::Planet::FFallenRock> Rock;
    void Reconcile();
    void BuildShape();
    UFUNCTION()
    void HashRelease();

    uint32 ShapeHash = 0;
    UPROPERTY(ReplicatedUsing=HashRelease)
    FGHRockRelease Release;
};
