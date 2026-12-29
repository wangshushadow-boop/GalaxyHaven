#pragma once

#include "Interaction/GHSite.h"
#include "Components/ActorComponent.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHConstruction.h"
#include "GHConstructionComponent.generated.h"

class AGHPlanetCharacter;
struct FGHStockPayment;
namespace GH::Building { struct FBlockPlan; }

// 随角色存活。建造、方块与绞盘共用一条按序处理的请求流和回执窗口。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHConstructionComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHConstructionComponent();

    void SetBuildMode(bool bActive);
    void ResetSession() { BuildCenter.Reset(); }
    GH::Interaction::FSiteArea GetBuildArea() const;
    GH::Building::EPlacement TracePlacement(FVector Eye, FVector Aim, FHitResult& Hit, int32* SnapTarget = nullptr) const;
    GH::Building::EPlacement PreviewSpanPoint(FVector Eye, FVector Aim, FGHBuildRequest& Anchor,
        int32 PreviousTarget = 0) const;
    GH::Building::EPlacement PreviewStock(const FGHBuildRequest& Intent, GH::Building::FConstructionPlan& Plan,
        FGHBuildRequest& Actual, FText* Hint = nullptr, FGHStockPayment* Payment = nullptr,
        const FQuat* Heading = nullptr) const;
    GH::Building::EPlacement PreviewDismantle(FVector Eye, FVector Aim, GH::Building::FPiece& Plan,
        FGHBuildRequest& Request) const;
    GH::Building::EPlacement PreviewJoint(FVector Eye, FVector Aim, int32 JointIndex,
        GH::Building::FPiece& Plan, FGHBuildRequest& Request, FVector* Marker = nullptr, int32* Total = nullptr) const;
    GH::Building::EPlacement PreviewBlast(FVector Eye, FVector Aim, GH::Building::FPiece& Plan,
        FGHBuildRequest& Request, TArray<int32>* Targets = nullptr) const;
    GH::Building::EPlacement PreviewBlock(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
        GH::Building::FPiece& Plan, FGHBuildRequest& Request) const;

    int32 SubmitWinchControl(EGHBuildAction Action);
    int32 SubmitBuild(const FGHBuildRequest& Request);
    const FGHBuildReply& GetBuildReply() const { return LastBuildReply; }

    UFUNCTION(Server, Reliable)
    void ServerBuild(const FGHBuildRequest& Request, int32 Operation);

    UFUNCTION(Server, Reliable)
    void ServerQueryBuild(int32 Operation);

    // 由服务端模块注册。共享模块不依赖专属模块。
    DECLARE_DELEGATE_RetVal_ThreeParams(GH::Building::EPlacement, FBuildDecision,
        AGHPlanetCharacter&, const FGHBuildRequest&, int32&);
    static FBuildDecision BuildAuthority;

private:
    AGHPlanetCharacter& Character() const;
    TOptional<FVector> BuildCenter;
    uint32 BuildSession = 0;
    UFUNCTION(Server, Reliable)
    void ServerSetBuildMode(bool bActive, uint32 Session);
    UFUNCTION(Client, Reliable)
    void ClientBuildCenter(uint32 Session, FVector Center);

    friend class FGHBuildAuthority;
    friend class UGHBlueprintComponent;
    GH::Building::EPlacement PreviewTarget(FVector Eye, FVector Aim, GH::Building::FPiece& Plan,
        FGHBuildRequest& Request, EGHBuildAction Action) const;
    GH::Building::EPlacement CommitPlacement(const FGHBuildRequest& Request,
        GH::Building::FConstructionPlan& Plan, FGHStockPayment&& Payment, int32& PieceId);

    GH::Building::EPlacement DecideBlock(const FGHBuildRequest& Request, int32& PieceId);
    double NextBlockShot = 0;
    GH::Building::EPlacement PlanBlocks(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
        GH::Building::FPiece& Preview, FGHBuildRequest& Actual, GH::Building::FBlockPlan* Out) const;

    UFUNCTION(Client, Reliable)
    void ClientBuildResult(int32 Operation, int32 PieceId, int32 Revision, uint8 Result, bool bReplay, EGHBuildAction Action, int32 InventoryRevision);

    int32 NextBuildOperation = 0;
#if WITH_DEV_AUTOMATION_TESTS
    TMap<int32,TPair<double,EGHBuildPattern>> BuildSent;
#endif
    int32 LastProcessedBuild = 0;
    struct FBuildReceipt
    {
        FGHBuildReply Reply;
        FGHBuildRequest Request;
    };
    TMap<int32, FBuildReceipt> BuildReceipts;
    FGHBuildReply LastBuildReply;
};
