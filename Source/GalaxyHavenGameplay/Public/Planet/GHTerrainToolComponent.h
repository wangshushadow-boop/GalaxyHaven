#pragma once

#include "Action/GHActorIntent.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Interaction/GHSite.h"
#include "Interaction/GHEditHistory.h"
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

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHTerrainReply
{
    GENERATED_BODY()

    UPROPERTY() bool bSuccess = false;
    UPROPERTY() FText Message;
    UPROPERTY() int32 Operation = 0;
    UPROPERTY() bool bReplay = false;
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
    DECLARE_DELEGATE_RetVal_ThreeParams(FGHTerrainReply, FDecision, UGHTerrainToolComponent&,
        const FGHActionEpoch&, const FGHTerrainRequest&);
    static FDecision Authority;
    DECLARE_DELEGATE_FourParams(FEditHandle, UGHTerrainToolComponent&, const FGHActionEpoch&,
        const FGHTerrainRequest&, int32);
    static FEditHandle EditHandle;
#if WITH_DEV_AUTOMATION_TESTS
    // 场景测试直接检查满仓、碰撞和过期命中，不经过工具冷却。
    DECLARE_DELEGATE_RetVal_SixParams(bool, FTestBrush, UGHTerrainToolComponent&, GH::Planet::FTerrainBrush,
        FVector, FVector, const FVector*, FText&);
    static FTestBrush TestBrush;
#endif

    int32 SubmitTerrain(const FGHTerrainRequest& Request);
    const FGHTerrainReply& GetTerrainReply() const { return LastReply; }
    UFUNCTION(Server, Reliable)
    void ServerEditTerrain(const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request, int32 Operation);

    void ResetSession(bool bSameOwner)
    {
        if (!bSameOwner) NextEditTime = 0.;
        History.Reset();
        LastReply = {};
        LastCut = {};
    }

private:
    friend class FGHTerrainAuthority;
    friend class FGHHomeSceneTest;
    friend class FGHFirstFlightTest;
    friend class FGHTerrainReceiptTest;
    AGHPlanetCharacter& Character() const;

    UFUNCTION(Client, Reliable)
    void ClientBrushResult(const FGHActionEpoch& Epoch, const FGHTerrainReply& Reply);

    TOptional<FGHTerrainReply> BeginEdit(const FGHTerrainRequest& Request, int32 Operation);
    FGHTerrainReply LastReply;
    GH::Interaction::TEditHistory<FGHTerrainRequest, FGHTerrainReply> History;
    GH::Planet::FDrillStroke LastCut;
    double NextEditTime = 0;
};
