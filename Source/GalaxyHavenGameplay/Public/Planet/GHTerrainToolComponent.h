#pragma once

#include "Action/GHActorIntent.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Interaction/GHSite.h"
#include "Building/GHHomeBuilding.h"
#include "Inventory/GHItemTypes.h"
#include "Planet/GHHomeTerrain.h"
#include "GHTerrainToolComponent.generated.h"

class AGHPlanetCharacter;
class AGHGalaxyGameState;

namespace GH::Planet
{
    inline TOptional<ETool> TerrainTool(EGHHeldItem Item)
    {
        switch (Item)
        {
        case EGHHeldItem::Shovel: return ETool::Fill;
        case EGHHeldItem::Drill: return ETool::Dig;
        default: return {};
        }
    }

    // 固定构件在世界空间连续取点，运动组在刚体空间取点。两端独立从射线命中推进。
    struct GALAXYHAVENGAMEPLAY_API FDrillStroke : Building::FOpening
    {
        uint32 Id = 0;
        int32 TargetId = 0;
        TWeakObjectPtr<AActor> Moving;
        FTransform Frame() const;
        bool Project(FVector Eye, FVector Aim, double Length, FHitResult& Hit) const;
        bool Advance(uint32 StrokeId, const FHitResult& Hit, double RadiusCm);
    };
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
    UPROPERTY() uint32 CoverageGeneration = 0;
    UPROPERTY() int32 TuningRevision = INDEX_NONE;
    UPROPERTY() int32 InventoryRevision = 0;
    UPROPERTY() int32 TreeId = INDEX_NONE;
    UPROPERTY() int32 TargetPiece = 0;
    UPROPERTY() uint32 DrillStroke = 0; // 仅标记同一次按压。客户端不传切削范围和上一落点。
    UPROPERTY() TWeakObjectPtr<AActor> MovingTarget;
};

// 预览与服务端共用命中规则。只有服务端能提交地形变化和钻切结果。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHTerrainToolComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHTerrainToolComponent();
    GH::Interaction::ESiteResult TraceBrush(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim, FHitResult& Hit,
        const GH::Planet::FDrillStroke* Stroke = nullptr) const;
    TArray<FIntVector> EditTerrain(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
        const FVector* ExpectedHit = nullptr, FText* Feedback = nullptr);

    int32 SubmitTerrain(const FGHTerrainRequest& Request);
    void ResetSession(bool bSameOwner)
    {
        if (!bSameOwner) NextEditTime = 0.;
        LastOperation = 0;
        LastCut = {};
    }

private:
    friend class FGHHomeSceneTest;
    friend class FGHFirstFlightTest;
    AGHPlanetCharacter& Character() const;

    UFUNCTION(Server, Reliable)
    void ServerEditTerrain(const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request, int32 Operation);

    UFUNCTION(Client, Reliable)
    void ClientBrushResult(const FGHActionEpoch& Epoch, bool bSuccess, const FText& Message);

    bool DrillObject(const FGHActionEpoch& Epoch, const FHitResult& Hit, const FGHTerrainRequest& Request,
        const GH::Planet::FTerrainBrush& Brush, FText& Feedback);
    int32 LastOperation = 0;
    GH::Planet::FDrillStroke LastCut;
    double NextEditTime = 0;
};
