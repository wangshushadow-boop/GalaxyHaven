#pragma once

#include "Action/GHActorIntent.h"
#include "Interaction/GHSite.h"
#include "Interaction/GHEditHistory.h"
#include "Components/ActorComponent.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHConstruction.h"
#include "GHConstructionComponent.generated.h"

class AGHPlanetCharacter;
struct FGHStockPayment;

// 每次接管角色，建造、方块与绞盘共用新的操作序号和回执窗口。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHConstructionComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHConstructionComponent();

    void SetBuildMode(bool bActive);
    void ResetSession(bool bSameOwner);
    bool InBuildSession() const { return BuildCenter.IsSet(); }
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
    // 预览返回现场构件。传入结算单时，修复返回修好的构件，试射只需命中下标。
    GH::Building::EPlacement PreviewBlock(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
        GH::Building::FPiece& Plan, FGHBuildRequest& Request, FGHStockPayment* Payment = nullptr,
        int32* TargetIndex = nullptr) const;

    int32 SubmitWinchControl(EGHBuildAction Action);
    int32 SubmitBuild(const FGHBuildRequest& Request);
    const FGHBuildReply& GetBuildReply() const { return LastBuildReply; }

    UFUNCTION(Server, Reliable)
    void ServerBuild(const FGHActionEpoch& Epoch, const FGHBuildRequest& Request, int32 Operation);

    UFUNCTION(Server, Reliable)
    void ServerQueryBuild(const FGHActionEpoch& Epoch, int32 Operation);

    // 由服务端模块注册。共享模块不依赖专属模块。
    DECLARE_DELEGATE_RetVal_ThreeParams(TOptional<GH::Building::EPlacement>, FBuildDecision,
        const FGHActorAuthority&, const FGHBuildRequest&, int32&);
    static FBuildDecision BuildAuthority;

    // 回执只传结果和动作。客户端沿用预览的语言和提示规则。
    DECLARE_DELEGATE_RetVal_TwoParams(FText, FBuildMessage, GH::Building::EPlacement, EGHBuildAction);
    static FBuildMessage BuildMessage;

private:
    AGHPlanetCharacter& Character() const;
    TOptional<FVector> BuildCenter;
    uint32 BuildSession = 0;
    UFUNCTION(Server, Reliable)
    void ServerSetBuildMode(const FGHActionEpoch& Epoch, bool bActive, uint32 Session);
    UFUNCTION(Client, Reliable)
    void ClientBuildCenter(const FGHActionEpoch& Epoch, uint32 Session, FVector Center);

    friend class FGHHomeSceneTest;
    friend class FGHBuildAuthority;
    friend class FGHArcheryTest;
    GH::Building::EPlacement PreviewTarget(FVector Eye, FVector Aim, GH::Building::FPiece& Plan,
        FGHBuildRequest& Request, EGHBuildAction Action) const;
    double NextBlockShot = 0;

    UFUNCTION(Client, Reliable)
    void ClientBuildResult(const FGHActionEpoch& Epoch, int32 Operation, int32 PieceId, int32 Revision, uint8 Result,
        bool bReplay, EGHBuildAction Action, int32 InventoryRevision);

    GH::Interaction::TEditHistory<FGHBuildRequest, FGHBuildReply> History;
#if WITH_DEV_AUTOMATION_TESTS
    TMap<int32,TPair<double,EGHBuildPattern>> BuildSent;
#endif
    FGHBuildReply LastBuildReply;
};
