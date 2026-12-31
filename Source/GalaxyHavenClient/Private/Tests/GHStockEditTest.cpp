#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintComponent.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockEditTest,"GalaxyHaven.Network.StockEdit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHStockEditTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        FGHInventorySnapshot Before;
        int32 Operation = 0, Seen = -1, Sent = -1;
        FVector Foot = FVector::ZeroVector;
        bool bReplay = false;
    };
    auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const int32 Rev = State ? State->Planet().Structures().Revision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Msg,int32 Code=0)
        {
            AddError(FString::Printf(TEXT("StockEdit %s rev=%d seen=%d code=%d"),Msg,Rev,Run->Seen,Code));
            return true;
        };
        if (FPlatformTime::Seconds()-Run->Start>80.) return Fail(TEXT("超时"));
        if (!State || !State->Planet().Structures().IsReady() || !State->Planet().Scene() || !State->Planet().Scene()->IsReady() ||
            !Pawn || !Pawn->GetPlayerState() || World->GetNetMode()!=NM_Client ||
            !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
            if (Other->GetLocalRole()==ROLE_SimulatedProxy) Peer=Other;
        if (!Peer || !Peer->GetPlayerState()) return false;
        const int32 Player = Pawn->GetPlayerState()->GetPlayerId();
        const bool Writer = Player<Peer->GetPlayerState()->GetPlayerId();
        const auto& Stock = Bag->GetSnapshot();
        const auto& Parts = State->Planet().Structures().Pieces();
        if (Rev<0 || Rev>3 || Rev>Run->Seen+1) return Fail(TEXT("漏版本或重复成交"));
        if (Run->Seen<0) Run->Before = Stock;
        if (Writer && Run->Operation)
        {
            const auto& Reply=Pawn->Construction().GetBuildReply();
            if (Reply.Operation!=Run->Operation || Reply.bReplay!=Run->bReplay) return false;
            if (Reply.Result!=EPlacement::Ready || Reply.PieceId!=1) return Fail(TEXT("施工拒绝"),int32(Reply.Result));
            if (Rev<Reply.Revision || Stock.Revision<Reply.InventoryRevision) return false;
        }
        if (Rev!=Run->Seen)
        {
            const int32 Paid=Writer && Rev>0 ? 1 : 0;
            const int32 Returned=Writer && Rev==3 ? 10 : 0;
            if (Stock.StockCount(1,EGHShape::Rod4)!=Run->Before.StockCount(1,EGHShape::Rod4)-Paid ||
                Stock.Quantity(GH::Inventory::Wood)!=Run->Before.Quantity(GH::Inventory::Wood)+Returned ||
                Stock.Revision!=Run->Before.Revision+Paid+int32(Returned>0))
                return Fail(TEXT("扣料或回收不正确"));
            if (Parts.Num()!=int32(Rev>0)) return Fail(TEXT("实例计数错误"));
            if (!NetworkChecks::StaticScene(*State,int32(Rev==1 || Rev==2))) return Fail(TEXT("截短或拆除后外观与碰撞不符"));
            if (Rev)
            {
                const auto& P=Parts[0];
                if (P.Id!=1 || P.bRemoved!=(Rev==3) || P.Body.IsValid()!=(Rev!=3) ||
                    Module::SpanCm(P.Spec)!=(Rev==1 ? 260. : 200.)) return Fail(TEXT("截短改变了实例或碰撞"));
                const auto Foot = P.Pose().TransformPosition(FVector(0.,0.,-Module::SpanCm(P.Spec)*.5));
                if (Rev==1) Run->Foot=Foot;
                else if (!Foot.Equals(Run->Foot,.05)) return Fail(TEXT("固定端漂移"));
            }
            Run->Seen=Rev;
        }
        // 观察端只在核实了每一版之后切换手持物，避免延迟时跨过中间版本。
        const auto Signal = Rev%2 ? GH::Pack::EEntry::Empty : GH::Pack::EEntry::Tunnel;
        if (!Writer && Rev<3)
        {
            if (Pawn->Hands().HeldEntry()!=uint8(Signal)) Pawn->Hands().EquipEntry(Signal);
            return false;
        }
        if (Rev==3)
        {
            if (Writer && !Run->bReplay)
            {
                Run->bReplay=true;
                Pawn->Construction().ServerQueryBuild(FGHActionEpoch(*Pawn), Run->Operation);
                return false;
            }
            UE_LOG(LogTemp,Display,TEXT("NetworkStockEdit OK player=%d builder=%d rev=3 rod=%d wood=%d"),
                Player,int32(Writer),int32(Writer),Writer?10:0);
            return true;
        }
        if (Run->Sent==Rev || Peer->Hands().HeldEntry()!=uint8(Signal)) return false;
        const auto Up=Pawn->GetActorUpVector();
        FGHBuildRequest Intent,Request;
        FConstructionPlan Plan;
        Intent.Eye=Pawn->GetActorLocation()+Up*50.;
        if (!Rev)
        {
            Intent.Spec.Shape=EGHShape::Rod4;
            Intent.Spec.Material=1;
            Intent.LengthCm=260.;
            for (int32 I=0;I<24;++I)
            {
                Intent.Aim=(Pawn->GetActorForwardVector().RotateAngleAxis(I*15.,Up)*3.-Up).GetSafeNormal();
                if (Pawn->Construction().PreviewStock(Intent,Plan,Request)==EPlacement::Ready && !Plan.bRisk) break;
            }
        }
        else
        {
            Intent.Action=Rev==1 ? EGHBuildAction::Shorten : EGHBuildAction::Dismantle;
            Intent.LengthCm=Rev==1 ? 200. : 0.;
            Intent.Aim=(Parts[0].Pose().GetLocation()-Intent.Eye).GetSafeNormal();
        }
        const auto Result=Pawn->Construction().PreviewStock(Intent,Plan,Request);
        if (Result!=EPlacement::Ready || Plan.bRisk) return Fail(TEXT("预览失败"),int32(Result));
        Run->Sent=Rev;
        Run->Operation=Pawn->Construction().SubmitBuild(Request);
        return !Run->Operation ? Fail(TEXT("请求未发送")) : false;
    }));
    return true;
}
#endif
