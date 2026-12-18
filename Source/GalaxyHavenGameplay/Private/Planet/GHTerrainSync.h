#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GHTerrainSync.generated.h"

USTRUCT()
struct FGHTerrainSample
{
    GENERATED_BODY()

    UPROPERTY()
    FIntVector Point = FIntVector::ZeroValue;

    UPROPERTY()
    float Density = 0;

    UPROPERTY()
    uint8 FillMaterial = 0;
};

// 挂在每个玩家自己的控制器上。同一条可靠通道负责首次补齐和后续增量。
UCLASS()
class UGHTerrainSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHTerrainSync();
    void BeginSync(FSimpleDelegate WhenReady);

private:
    void Queue(const TSet<FIntVector>& Points);
    void SendNext();

    UFUNCTION(Client, Reliable)
    void ClientSamples(uint32 Sequence, int32 TerrainRevision, const TArray<FGHTerrainSample>& Samples);

    UFUNCTION(Server, Reliable)
    void ServerApplied(uint32 Sequence);

    FSimpleDelegate OnCaughtUp;
    TSet<FIntVector> Pending;
    uint32 LastSent = 0;
    bool bSending = false;
};
