#pragma once

#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Planet/GHHomeTerrain.h"
#include "GHTerrainToolComponent.generated.h"

class AGHPlanetCharacter;
class AGHGalaxyGameState;

namespace GH::Planet
{
    enum class EBrushResult { Ready, Miss, TooFar, Overlap, Blocked, Pending };
}

// 射线和版本来自同一次预览。专服根据命中法线决定挖球还是钻洞。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHTerrainRequest
{
    GENERATED_BODY()

    FGHTerrainRequest() = default;
    FGHTerrainRequest(const AGHGalaxyGameState& State, const GH::Planet::FTerrainBrush& Brush,
        FVector Origin, FVector Direction, FVector Hit);

    UPROPERTY() FVector_NetQuantize10 Eye = FVector::ZeroVector;
    UPROPERTY() FVector_NetQuantizeNormal Aim = FVector::ZeroVector;
    UPROPERTY() FVector_NetQuantize10 ImpactPoint = FVector::ZeroVector;
    UPROPERTY() uint8 Tool = 0;
    UPROPERTY() uint8 RadiusSteps = 0;
    UPROPERTY() int32 TerrainRevision = INDEX_NONE;
    UPROPERTY() int32 BuildRevision = INDEX_NONE;
    UPROPERTY() int32 TuningRevision = INDEX_NONE;
    UPROPERTY() int32 InventoryRevision = 0;
    UPROPERTY() int32 TreeId = INDEX_NONE;
    UPROPERTY() int32 TargetPiece = 0;
    UPROPERTY() TWeakObjectPtr<AActor> MovingTarget;
};

// 预览与服务端共用命中规则。只有服务端能提交地形变化和钻切结果。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHTerrainToolComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHTerrainToolComponent();
    GH::Planet::EBrushResult TraceBrush(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim, FHitResult& Hit) const;
    TArray<FIntVector> EditTerrain(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
        const FVector* ExpectedHit = nullptr, FText* Feedback = nullptr);

    int32 SubmitTerrain(const FGHTerrainRequest& Request);

private:
    AGHPlanetCharacter& Character() const;

    UFUNCTION(Server, Reliable)
    void ServerEditTerrain(const FGHTerrainRequest& Request, int32 Operation);

    UFUNCTION(Client, Reliable)
    void ClientBrushResult(bool bSuccess, const FText& Message);

    bool DrillObject(const FHitResult& Hit, const FGHTerrainRequest& Request,
        const GH::Planet::FTerrainBrush& Brush, FText& Feedback);
    int32 NextOperation = 0;
    int32 LastProcessed = 0;
    double NextEditTime = 0;
};
