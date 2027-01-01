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
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "UI/Journey/GHCampWidgets.h"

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
        TWeakObjectPtr<AGHPlanetCharacter> Peer;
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
            if (!Bag.Revision || !Bag.Layout.Version || !Local->CanSendInput() ||
                !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            const int32 Id = Local->GetPlayerState()->GetPlayerId();
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
            {
                if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                const int32 Peer = Other->GetPlayerState()->GetPlayerId();
                if (Id < 0 || Peer < 0 || Id == Peer) continue;
                Run->Owner = FMath::Min(Id, Peer);
                Run->Peer = Other;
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
                Session->Feedback() == &Reply && Reply.Id == Run->Request && Reply.Result == EGHResult::Success && Reply.bReplay);

            // 模拟最后一次操作来自旧角色、上一条生命或同人同命的上一次接管。
            TGuardValue<FGHMotionInput> RestoreInput(Session->Input, FGHMotionInput{});
            TGuardValue<FGHJourneyRequest> RestoreSent(Session->Sent, FGHJourneyRequest{});
            TGuardValue<FGHReceipt> RestoreReply(Session->Reply, FGHReceipt{});
            const auto Idle = GH::Camp::ReplyText(*Session);
            auto& Sent = Session->Sent;
            Sent.Action = EGHAction::Guard;
            Sent.Id = Run->Request;
            Sent.Motion.Capture(*Local);
            auto Other = Sent.Motion, PreviousLife = Sent.Motion, PreviousControl = Sent.Motion;
            Other.Source = Run->Peer;
            PreviousLife.Life = PreviousLife.Life == 1 ? 2 : 1;
            PreviousControl.Control = PreviousControl.Control == 1 ? 2 : 1;
            const auto FailItems = [&]
            {
                Inventory->ClientMoveRejected_Implementation(Sent.Motion, EGHResult::Blocked);
                Inventory->ClientDropResult_Implementation(Sent.Motion, EGHDropSource::Bag, false);
                Inventory->ClientDropResult_Implementation(Sent.Motion, EGHDropSource::Stock, false);
            };
            const auto NoItemFailures = [&]
            {
                return Inventory->ConsumeMoveFailure() == EGHResult::Success &&
                    !Inventory->ConsumeDropFailure(EGHDropSource::Bag) && !Inventory->ConsumeDropFailure(EGHDropSource::Stock);
            };
            FGHReceipt Failure;
            Failure.Action = Sent.Action;
            Failure.Result = EGHResult::Blocked;
            for (const auto& Old : {Other, PreviousLife, PreviousControl})
            {
                FailItems();
                Inventory->ClientMoveRejected_Implementation(Old, EGHResult::Stale);
                Inventory->ClientDropResult_Implementation(Old, EGHDropSource::Bag, true);
                TestTrue(TEXT("迟到的旧回执不覆盖当前穿戴和丢弃提示，每项仅消费一次"),
                    Inventory->ConsumeMoveFailure() == EGHResult::Blocked && Inventory->ConsumeDropFailure(EGHDropSource::Bag) &&
                    Inventory->ConsumeDropFailure(EGHDropSource::Stock) && NoItemFailures());
                Failure.Id = ++Sent.Id;
                TestTrue(TEXT("仅当前操作等待确认"), Session->AwaitingReceipt() && !Session->Feedback());
                Session->ClientReceipt_Implementation(Failure);
                TestTrue(TEXT("当前失败正常提示"), Session->Feedback() == &Reply && !GH::Camp::ReplyText(*Session).EqualTo(Idle));
                TGuardValue<FGHMotionIntent> RestoreMotion(Sent.Motion, Old);
                TestTrue(TEXT("已缓存的旧提示立即失效"), !Session->Feedback() && GH::Camp::ReplyText(*Session).EqualTo(Idle));
                Failure.Id = ++Sent.Id;
                TestFalse(TEXT("旧操作不阻塞新角色"), Session->AwaitingReceipt());
                Session->ClientReceipt_Implementation(Failure);
                TestTrue(TEXT("迟到回执保留业务序号但不恢复提示"), Reply.Id == Failure.Id &&
                    !Session->Feedback() && GH::Camp::ReplyText(*Session).EqualTo(Idle));
            }
            // 控制和业务回执走不同通道。先到的回执与晚到的同号重放都属于原会话。
            TGuardValue<int32> RestoreDiscard(Session->DiscardThrough, 0);
            const auto Initial = Local->ControlEpoch;
            if (!TestTrue(TEXT("控制快照关联原会话"), Initial.Id && Initial.Binding)) return true;
            ON_SCOPE_EXIT
            {
                Local->ControlEpoch = Initial;
                Local->SyncClientBinding();
            };
            FailItems();
            {
                TGuardValue<int32> NewLife(Local->Actions().LifeId, PreviousLife.Life);
                TestTrue(TEXT("复活后不显示原生命未读的穿戴和丢弃提示"), NoItemFailures());
            }
            FailItems();
            Local->AdvanceControl();
            Local->OnRep_ControlEpoch(Initial);
            TestTrue(TEXT("换控后不显示旧角色未读的穿戴和丢弃提示"), NoItemFailures());
            TestTrue(TEXT("换控保留业务版本，隐藏旧提示"), Session->LastInSession() == &Reply &&
                Reply.Id == Failure.Id && !Session->Feedback());
            Failure.bReplay = true;
            Session->ClientReceipt_Implementation(Failure);
            TestTrue(TEXT("同号重放仍有效"), Reply.bReplay && !Session->Feedback());

            Sent.Action = EGHAction::StartRecipe;
            Sent.Motion.Capture(*Local);
            FGHReceipt Completed;
            Completed.Action = Sent.Action;
            Completed.Result = EGHResult::Success;
            Completed.Id = ++Sent.Id;
            Completed.Revision = J.Revision;
            const auto Repossessed = Local->ControlEpoch;
            Inventory->ClientMoveRejected_Implementation({}, EGHResult::NoRoom);
            Local->AdvanceControl();
            Local->OnRep_ControlEpoch(Repossessed);
            TestTrue(TEXT("同会话换控保留背包整理提示"), Inventory->ConsumeMoveFailure() == EGHResult::NoRoom);
            Session->ClientReceipt_Implementation(Completed);
            TestTrue(TEXT("重控后才送达的成功工单只更新原会话记录"), !Session->AwaitingReceipt() &&
                !Session->Feedback() && Session->LastInSession() == &Reply && Reply.Id == Completed.Id &&
                Reply.Result == EGHResult::Success && Reply.Revision == J.Revision);

            // 同一角色原地换绑。派工和按压可能同时在途，在新会话到达时一起作废。
            const auto PreviousReply = Reply.Id;
            Sent.Motion.Capture(*Local);
            Failure.Action = Sent.Action;
            Failure.bReplay = false;
            Failure.Id = ++Sent.Id;
            TestTrue(TEXT("派工等待到站"), Session->AwaitingReceipt());
            auto& Moves = Local->Actions();
            Moves.Predict(EGHAction::Charge, Sent.Id, 0, 0);
            Moves.Buffered.Move = EGHMotion::Roll;
            Moves.Buffered.ExpiresMs = MAX_int64;
            Moves.RefreshTickEnabled();
            if (!TestTrue(TEXT("本地等待按压确认，闪避在缓存中"), Moves.IsPredicting() &&
                Moves.IsComponentTickEnabled())) return true;
            const auto Previous = Local->ControlEpoch;
            Inventory->ClientMoveRejected_Implementation({}, EGHResult::NoRoom);
            Local->AdvanceControl();
            ++Local->ControlEpoch.Binding;
            Local->OnRep_ControlEpoch(Previous);
            TestTrue(TEXT("换绑后旧会话的背包整理提示失效"), NoItemFailures());
            TestTrue(TEXT("换绑解除等待、丢弃预测和缓存，保留旧业务记录"), !Session->AwaitingReceipt() &&
                !Session->Feedback() && !Session->LastInSession() && Reply.Id == PreviousReply &&
                Sent.Id == Failure.Id && !Sent.Motion.Resolve(PC) && !Moves.IsPredicting() &&
                Moves.Buffered.Move == EGHMotion::Idle && !Moves.IsComponentTickEnabled());
            Sent.Motion.Capture(*Local);
            ++Sent.Id;
            Local->SyncClientBinding();
            Completed.bReplay = true;
            Session->ClientReceipt_Implementation(Completed);
            TestTrue(TEXT("原会话同号重放不复活"), !Reply.bReplay && !Session->LastInSession());
            Session->ClientReceipt_Implementation(Failure);
            TestTrue(TEXT("旧工单回执不影响同一角色新请求"), Session->AwaitingReceipt() && Reply.Id == PreviousReply);
            Failure.Id = Sent.Id;
            Session->ClientReceipt_Implementation(Failure);
            TestTrue(TEXT("新工单正常结束等待"), !Session->AwaitingReceipt() && Session->Feedback() == &Reply &&
                Session->LastInSession() == &Reply);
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkTravelNetworkTest, "GalaxyHaven.Network.WorkTravel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWorkTravelNetworkTest::RunTest(const FString&)
{
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        int32 Wood = 0, Revision = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 120.)
        {
            AddError(TEXT("等待个人代工回执和成品超时"));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
        auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Journey || !Inventory || !Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client)
            return false;
        const auto& Bag = Inventory->GetSnapshot();
        if (!Run->Revision)
        {
            if (!Bag.Revision || !Bag.Layout.Version || !Local->CanSendInput() ||
                !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            Run->Revision = Bag.Revision;
            Run->Wood = Bag.Quantity(GH::Inventory::Wood);
            return !TestTrue(TEXT("连接共享工位"), Journey->Send(EGHAction::Open) > 0);
        }
        const auto& Order = Journey->State().Production.Places[0].Order;
        const auto& Receipt = Journey->Last();
        if (Order.Stage != EGHOrder::Ready || Receipt.Action != EGHAction::StartRecipe ||
            Receipt.Result != EGHResult::Success || Bag.Revision < Receipt.Inventory) return false;
        if (!TestTrue(TEXT("每个雇主仅有一份代工消耗和待领成品"), Order.Id == 1 && Order.DefinitionId == 2001 &&
            Order.Produced(GH::Inventory::Plank) == 1 && Bag.Revision == Run->Revision + 1 &&
            Bag.Quantity(GH::Inventory::Wood) == Run->Wood - 2)) return true;
        UE_LOG(LogTemp, Display, TEXT("NetworkWorkTravel OK owner=%d order=1 wood=2"), Local->GetPlayerState()->GetPlayerId());
        return true;
    }));
    return true;
}
#endif
