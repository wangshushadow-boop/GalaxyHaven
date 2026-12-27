#pragma once

#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Planet/GHHomeTerrain.h"
#include "GHTerrainToolComponent.generated.h"

class AGHPlanetCharacter;

namespace GH::Planet
{
    enum class EBrushResult { Ready, Miss, TooFar, Overlap, Blocked };
}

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

    UFUNCTION(Server, Reliable)
    void ServerEditTerrain(uint8 Tool, FVector_NetQuantize10 Eye, FVector_NetQuantizeNormal Aim,
        FVector_NetQuantize10 ExpectedHit, int32 InventoryRevision, uint8 RadiusSteps, int32 TuningRevision = 0,
        int32 TargetPiece = 0, AActor* MovingTarget = nullptr, int32 BuildVersion = 0);

private:
    AGHPlanetCharacter& Character() const;

    UFUNCTION(Client, Reliable)
    void ClientBrushResult(bool bSuccess, const FText& Message);

    bool DrillObject(const FHitResult& Hit, int32 TargetPiece, AActor* MovingTarget, int32 BuildVersion,
        const GH::Planet::FTerrainBrush& Brush, FText& Feedback);
    double NextEditTime = 0;
};
