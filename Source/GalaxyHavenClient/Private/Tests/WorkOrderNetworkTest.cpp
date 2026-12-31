#include "Journey/GHJourney.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHMaterials.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkOrderNetworkTest, "GalaxyHaven.Network.WorkOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWorkOrderNetworkTest::RunTest(const FString&)
{
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        int32 Request = 0;
        int32 Dispatch = 0;
        FGHReceipt Canceled;
        int32 Owner = INDEX_NONE;
        int32 Wood = 0;
        int32 Inventory = 0;
        int32 Layout = 0;
        bool bFirst = false;
        bool bOperating = false;
        bool bRunning = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        using namespace GH::Inventory;
        if (FPlatformTime::Seconds() - Run->Start > 85.)
        {
            AddError(FString::Printf(TEXT("等待工人工单超时，物主=%d 运转=%d 加工=%d"),
                Run->Owner, Run->bOperating, Run->bRunning));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
        auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Session || !Inventory || !Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client)
            return false;
        const auto& Bag = Inventory->GetSnapshot();
        const auto& J = Session->State();
        const auto& Workplace = J.Production.Places.Last();
        if (!Run->Request)
        {
            if (!Bag.Revision || !Bag.Layout.Version || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            const int32 Id = Local->GetPlayerState()->GetPlayerId();
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
            {
                if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                const int32 Peer = Other->GetPlayerState()->GetPlayerId();
                if (Id < 0 || Peer < 0 || Id == Peer) continue;
                Run->Owner = FMath::Min(Id, Peer);
                Run->bFirst = Id < Peer;
                Run->Wood = Bag.Quantity(Wood);
                Run->Inventory = Bag.Revision;
                Run->Layout = Bag.Layout.Version;
                Run->Request = Session->Send(EGHAction::Open);
                if (!Run->Request) AddError(TEXT("无法连接公共营地"));
                return !Run->Request;
            }
            return false;
        }
        const auto& Reply = Session->Last();
        if (Reply.Id != Run->Request || J.Revision < Reply.Revision) return false;
        if (Run->Dispatch)
        {
            if (Reply.Inventory > Bag.Revision || Reply.Layout > Bag.Layout.Version) return false;
            if (Run->Dispatch == 1)
            {
                if (!TestTrue(TEXT("途中销毁拒绝旧请求，取消不扣款"), Reply.Result == EGHResult::Stale &&
                    Workplace.Order.Id == 1 && Bag.Revision == Run->Inventory + 4)) return true;
                Run->Canceled = Reply;
                Run->Request = Session->SendWork(0, 2001);
                ++Run->Dispatch;
                if (!Run->Request) AddError(TEXT("不能重新派工"));
                return !Run->Request;
            }
            if (!TestTrue(TEXT("成功回执抵达时已扣料一次，成品仍等待领取"), Reply.Result == EGHResult::Success &&
                Workplace.Order.Id == 2 && Bag.Revision == Run->Inventory + 5 &&
                Bag.Quantity(Wood) == Run->Wood - 4 && Bag.Quantity(Plank) == 1)) return true;
            if (Run->Dispatch == 2)
            {
                ++Run->Dispatch;
                Session->ServerAct(Session->LastRequest());
                return false;
            }
            if (!Reply.bReplay) return false;
            // 让上次被撤销的工单回执最后抵达，不得覆盖同号重放或恢复等待。
            Session->ClientReceipt_Implementation(Run->Canceled);
            TestTrue(TEXT("晚到旧回执不覆盖已确认的新工单"), !Session->AwaitingReceipt() &&
                Session->Last().Id == Run->Request && Session->Last().Result == EGHResult::Success && Session->Last().bReplay);
            return true;
        }
        if (!TestTrue(TEXT("玩家只连接营地，不替工人发出生产请求"),
            Reply.Action == EGHAction::Open && Reply.Result == EGHResult::Success &&
            Session->LastRequest().Id == Run->Request)) return true;
        if (!IsValid(J.Camp)) return false;
        float Age = 0.f;
        if (Local->Hands().GetGesture(Age) != EGHWorkGesture::None)
        {
            AddError(TEXT("工人操作不应向玩家发送工作手势"));
            return true;
        }
        const bool bOperating = J.Camp->IsOperating();
        Run->bOperating |= bOperating;
        const auto& Order = Workplace.Order;
        if (Run->bFirst)
        {
            Run->bRunning |= Order.Stage == EGHOrder::Running;
            if (Order.Stage != EGHOrder::Collected || Bag.Quantity(Plank) != 1) return false;
            // 满包夹具填满再腾空，另两次库存写入来自开工和领取。
            if (!TestTrue(TEXT("只有物主获得一份加工产物"), Run->bRunning && J.Revision == Reply.Revision + 3 &&
                Order.Id == 1 && Order.DefinitionId == 2001 && !Order.FacilityId && Order.Consumed(Wood) == 2 &&
                Order.Produced(Plank) == 1 && Bag.Quantity(Wood) == Run->Wood - 2 &&
                Bag.Revision == Run->Inventory + 4 && Bag.Layout.Version == Run->Layout + 4)) return true;
        }
        else if (!TestTrue(TEXT("旁观玩家不继承工单或库存变化"), J.Revision == Reply.Revision &&
            !Order.Id && Order.Stage == EGHOrder::Idle && Bag.Revision == Run->Inventory &&
            Bag.Layout.Version == Run->Layout && Bag.Quantity(Wood) == Run->Wood && !Bag.Quantity(Plank))) return true;
        // 营地与个人日志走各自的复制通道，等两者都到达。
        if (!Run->bOperating || bOperating) return false;
        if (Run->bFirst && !J.Production.Farm.bHired) return false;
        UE_LOG(LogTemp, Display, TEXT("NetworkWorkOrder OK first=%d owner=%d order=%d wood=%d plank=%d cycle=1"),
            Run->bFirst, Run->Owner, Order.Id, Run->Wood - Bag.Quantity(Wood), Bag.Quantity(Plank));
        if (!Run->bFirst) return true;
        Run->Dispatch = 1;
        Run->Request = Session->SendWork(0, 2001);
        if (!TestTrue(TEXT("从家园公共工位派工"), Run->Request > 0)) return true;
        Session->ServerAct(Session->LastRequest()); // 到站前重发同一请求不能再创建一名工人。
        return false;
    }));
    return true;
}
#endif
