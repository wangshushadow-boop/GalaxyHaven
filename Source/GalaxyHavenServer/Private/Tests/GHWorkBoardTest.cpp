#include "AI/GHWorkBoard.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWorkApproach.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Production/GHProductionPlans.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHOnlineSession.h"
#include "Players/GHPlayerSession.h"
#include "Journey/GHJourneyService.h"
#include "Action/GHPlayerTransactions.h"
#include "Production/GHProductionService.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Planet/GHPlanetCharacter.h"
#include "SmartObjectComponent.h"
#include "SmartObjectSubsystem.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPlayerSave.h"
#include "Tests/GHWorkRequest.h"
#include "Tests/GHWorkTravel.h"

namespace GH::WorkTests
{
    using A = EGHAction;
    using R = EGHResult;
    using namespace GH::Inventory;

    static bool Reserved(const FGHJournal& J)
    {
        const auto Pending = J.PendingGrants();
        if (Pending.Orders.Num() != 1) return false;
        const auto& Order = Pending.Orders[0];
        // H1 公共工位不随租约封存，只预留成品，不预留重复退料。
        return Order.Delivery.IsValidIndex(Plank) && Order.Delivery[Plank] == 1 && Order.Alternative.IsEmpty();
    }

    // 静态夹具只验证同帧占位竞争。后半段从真实玩家请求驱动行走、撤销和重试。
    static AGHPlanetCharacter* AtSlot(AGHFieldStation& Station, double Side)
    {
        const auto Start = FGHWorkSlots::WorkPoint(Station) + Station.GetActorForwardVector() * Side +
            Station.GetActorUpVector() * 90.;
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Pawn = Station.GetWorld()->SpawnActor<AGHPlanetCharacter>(Start, Station.GetActorRotation(), Params);
        if (Pawn)
        {
            Pawn->SetActorEnableCollision(false);
            Pawn->SetReplicates(false);
        }
        return Pawn;
    }

    static R Execute(const FWorkAssignment& Job)
    {
        return FGHProductionService::ExecuteWork(Job.Ticket, Job.Snapshot, Job.Claim);
    }

    static bool ChangePlanks(UGHInventoryComponent& Bag, int32 Delta)
    {
        const auto& Current = Bag.GetSnapshot();
        auto Next = Current;
        FAmounts Changes{};
        Changes[Plank] = Delta;
        return Next.PlanMaterials(Changes) == EChange::Success &&
            Bag.CommitSnapshot(MoveTemp(Next), Current.Revision, Current.Layout.Version, [] {}) == EGHResult::Success;
    }

    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        TWeakObjectPtr<AGHPlanetCharacter> First, Second;
        TWeakObjectPtr<UGHPlayerSession> Owner;
        int32 Journal = 0, Inventory = 0, Layout = 0, InitialWood = 0;
        TOptional<FWorkAssignment> Abandoned, Expiring, ExpiringReceipt;
        FGHProductionOrder Manual;
        bool bCancelled = false, bWalking = false, bArrived = false, bCommitted = false;

        ~FRun()
        {
            if (First.IsValid()) First->Destroy();
            if (Second.IsValid()) Second->Destroy();
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkBoardTest, "GalaxyHaven.Server.WorkBoard",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWorkBoardTest::RunTest(const FString&)
{
    using namespace GH::WorkTests;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestTrue(TEXT("在线锯木工单场景"), World && FParse::Param(FCommandLine::Get(), TEXT("GHWorkOrder"))))
        return false;

    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run, World]
    {
        if (!IsValid(World) || FPlatformTime::Seconds() - Run->Start > 110.)
        {
            AddError(TEXT("等待两名在线玩家和真实工单计时超时"));
            return true;
        }
        TArray<FParticipant, TInlineAllocator<2>> Players;
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            auto* PC = It->Get();
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Pawn || !Pawn->GetPlayerState() || Pawn->Health() <= 0) continue;
            auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
            auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
            if (Session && Bag && IsValid(Session->State().Camp))
                Players.Add({Pawn->GetPlayerState()->GetPlayerId(), Pawn, Session, Bag});
        }
        if (Players.Num() != 2) return false;
        if (Players[0].Id > Players[1].Id) Players.Swap(0, 1);
        const auto& Owner = Players[0];
        const auto& Observer = Players[1];
        const FGHActorAuthority ObserverAuthority(*Observer.Pawn);
        auto& Session = *Owner.Session;
        const auto& J = Session.State();
        const auto& Workplace = J.Production.Places.Last();
        const auto& Bag = Owner.Bag->GetSnapshot();
        auto& Camp = *J.Camp.Get();
        auto* Subsystem = World->GetSubsystem<UGHWorkSubsystem>();
        if (!TestTrue(TEXT("玩家共享营地，工单各自独立"), Subsystem && !Workplace.Station &&
            Observer.Session->State().Camp == &Camp && !Observer.Session->State().Production.Places[0].Order.Id)) return true;
        auto& Board = Subsystem->Board();
        if (Run->Manual.Id)
        {
            const auto& Order = Workplace.Order;
            auto* Journey = Session.GetOwner()->FindComponentByClass<UGHJourney>();
            if (!TestNotNull(TEXT("代工请求通道"), Journey)) return true;
            for (auto* Worker : TActorRange<AGHPlanetCharacter>(World))
            {
                auto* Walk = Worker->FindComponentByClass<UGHWorkApproach>();
                if (!Walk) continue;
                if (!TestTrue(TEXT("临时农工无控制器和玩家资产"), !Worker->GetController() &&
                    !UGHInventoryComponent::ForPlayer(*Worker) && !Worker->HasSkill(3001))) return true;
                if (!TestTrue(TEXT("移动中等待同一请求，无提前扣料或开工"), Journey->HasPendingWork() &&
                    Walk->OnFinished.IsBound() && !Camp.IsOperating() && Order.Id == 1 &&
                    Bag.Revision == Run->Inventory + 4 && Bag.Quantity(Wood) == Run->InitialWood - 2)) return true;
                if (Run->bWalking || Worker->GetVelocity().SizeSquared() <= 100. ||
                    !Worker->GetCharacterMovement()->IsMovingOnGround() || FGHWorkSlots::Arrived(Camp, *Worker)) continue;
                if (!Run->bCancelled)
                {
                    Run->bCancelled = true;
                    Worker->Destroy();
                    return !TestTrue(TEXT("途中销毁立即结束等待，重试可重新派工"), !Journey->HasPendingWork() &&
                        !Camp.IsOperating() && Bag.Revision == Run->Inventory + 4);
                }
                Run->bWalking = true;
                // 在真实到站和库存通知之间销毁工人，EndPlay 不得抢先把成功回执改成中断。
                auto Complete = MoveTemp(Walk->OnFinished);
                Walk->OnFinished.BindWeakLambda(Journey, [Run, Journey, Inventory = Owner.Bag, Complete](
                    const FWorkTicket& Ticket, AGHPlanetCharacter* Arrived)
                {
                    if (!Arrived || !Complete.IsBound() || !IsValid(Inventory)) return false;
                    auto Original = MoveTemp(Inventory->WearChanged);
                    Inventory->WearChanged.BindLambda([&](uint8 Worn, bool bPack)
                    {
                        Original.ExecuteIfBound(Worn, bPack);
                        const bool bAtSlot = Ticket.Station.IsValid() && FGHWorkSlots::Arrived(*Ticket.Station.Get(), *Arrived);
                        Arrived->Destroy();
                        Run->bArrived = bAtSlot && Journey->HasPendingWork();
                    });
                    const bool bFinished = Complete.Execute(Ticket, Arrived);
                    Inventory->WearChanged = MoveTemp(Original);
                    Run->bCommitted = bFinished && !Journey->HasPendingWork();
                    return bFinished;
                });
            }
            if (Order.Stage == EGHOrder::Running && !TestTrue(TEXT("代工中同步销毁不提前取消，工单和扣料共同提交"),
                Run->bArrived && Run->bCommitted && Order.Stage == Run->Manual.Stage && Reserved(J) &&
                J.Revision == Run->Journal + 4 && Bag.Revision == Run->Inventory + 5 &&
                Bag.Layout.Version == Run->Layout + 5 && Bag.Quantity(Wood) == Run->InitialWood - 4)) return true;
            if (Order.Stage != EGHOrder::Ready) return false;
            TestTrue(TEXT("代工重试仅提交一次，工时、材料及产出与手动开工一致"),
                Run->bCancelled && Run->bWalking && Run->bArrived && Run->bCommitted && Order.Id == Run->Manual.Id &&
                Order.DurationMs == Run->Manual.DurationMs && Order.Inputs == Run->Manual.Inputs &&
                Order.Outputs == Run->Manual.Outputs && Order.HomeId == Run->Manual.HomeId && J.Revision == Run->Journal + 5 &&
                Bag.Revision == Run->Inventory + 5 && Bag.Layout.Version == Run->Layout + 5 &&
                Bag.Quantity(Wood) == Run->InitialWood - 4 && Bag.Quantity(Plank) == 1 &&
                !Observer.Session->State().Production.Places[0].Order.Id);
            return true;
        }
        if (!Run->Abandoned)
        {
            Run->Owner = &Session;
            Run->Journal = J.Revision;
            Run->Inventory = Bag.Revision;
            Run->Layout = Bag.Layout.Version;
            Run->InitialWood = Bag.Quantity(Wood);
            if (!CheckTravel(*this, Camp, *Owner.Pawn)) return true;
            Run->First = AtSlot(Camp, 60.);
            Run->Second = AtSlot(Camp, -60.);
            if (!TestTrue(TEXT("两个工人均可接近工位"), Run->First.IsValid() && Run->Second.IsValid() &&
                Camp.InReach(*Run->First.Get()) && Camp.InReach(*Run->Second.Get()))) return true;
            auto& First = *Run->First.Get();
            auto& Second = *Run->Second.Get();
            if (!TestTrue(TEXT("玩家与工人共用开工查询，营地不能代替指定工坊或领取空单"),
                GH::Production::WorkOption(Owner.Pawn, J, A::StartRecipe).Selected<AGHFieldStation>() == &Camp &&
                GH::Production::WorkOption(&First, J, A::StartRecipe).Selected<AGHFieldStation>() == &Camp &&
                GH::Production::WorkOption(&First, J, A::StartRecipe, 123).Status() == R::Invalid &&
                GH::Production::WorkOption(&First, J, A::Collect).Status() == R::NotReady)) return true;
            if (!TestTrue(TEXT("不能将玩家或非工单操作授权给工作板"),
                !Board.Authorize(FGHActorAuthority(*Owner.Pawn), *Owner.Pawn, Camp, A::StartRecipe, SawPlank) &&
                !Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::Harvest, SawPlank))) return true;

            const auto Revocable = Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("农工没有个人背包"), Revocable && !UGHInventoryComponent::ForPlayer(First))) return true;
            bool bPlanned = false, bPublished = false;
            const auto Trial = [&](UGHInventoryComponent& Materials)
            {
                const auto& Items = Materials.GetSnapshot();
                return GH::Players::FInventoryAction{First, Revocable->Employer, Materials}.Apply(
                    {A::StartRecipe, J.Revision, Items.Revision, Items.Layout.Version},
                    [&](FGHInventorySnapshot& Next)
                    {
                        bPlanned = true;
                        FAmounts Cost{};
                        Cost[Wood] = -2;
                        if (!Board.Revoke(Session, Revocable->JobId)) return R::Invalid;
                        return InventoryResult(Next.PlanMaterials(Cost));
                    }, [&]{ bPublished = true; }, [&]{ return Board.IsApproaching(*Revocable); });
            };
            if (!TestTrue(TEXT("不能试算旁观者材料，雇主在试算期间撤回任务也不能扣料或提交工单"),
                Trial(*Observer.Bag) == R::Stale && !bPlanned && Trial(*Owner.Bag) == R::Stale && bPlanned &&
                !bPublished && Bag.Revision == Run->Inventory && Bag.Quantity(Wood) == Run->InitialWood &&
                J.Revision == Run->Journal && !Workplace.Order.Id)) return true;

            const auto Probe = Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("授权尚未占位时不创建工位组件"),
                Probe && !Camp.FindComponentByClass<USmartObjectComponent>())) return true;
            const auto Held = Board.TryClaim(Probe->JobId, First);
            if (!TestTrue(TEXT("到站占位成功"), Held && Board.TryOccupy(Held->Claim))) return true;
            auto* Component = Camp.FindComponentByClass<USmartObjectComponent>();
            auto* System = World->GetSubsystem<USmartObjectSubsystem>();
            auto* Events = System && Component ? System->GetEventDelegate(Component->GetRegisteredHandle()) : nullptr;
            if (!TestTrue(TEXT("到站才创建并注册工位组件"), Events != nullptr)) return true;
            const auto Reopened = MakeShared<TOptional<FWorkTicket>>();
            Events->AddWeakLambda(Subsystem, [Subsystem, Ticket = *Probe, Reopened](const FSmartObjectEventData& Event)
            {
                if (Event.Reason != ESmartObjectChangeReason::OnReleased || !Ticket.Employer.BoundSession() ||
                    !Ticket.Worker.IsValid() || !Ticket.Station.IsValid()) return;
                auto& Work = Subsystem->Board();
                if (!Work.Revoke(*Ticket.Employer.Session.Get(), Ticket.JobId)) return;
                const auto Next = Work.Authorize(Ticket.Employer, *Ticket.Worker.Get(),
                    *Ticket.Station.Get(), Ticket.Action, Ticket.DefinitionId);
                if (Next && FGHProductionService::PerformWork(Next->JobId, *Ticket.Worker.Get()) == R::Busy)
                    *Reopened = Next;
            });
            if (!TestTrue(TEXT("释放回调可撤销末票再授权，嵌套占位返回忙，旧组件在广播后回收"),
                Board.Release(Held->Claim) && Reopened->IsSet() &&
                !Camp.FindComponentByClass<USmartObjectComponent>())) return true;

            // 物主始终在营地，工人在占位之后离开。实际提交必须复查工人自己的交互距离。
            const auto Away = *Reopened;
            if (!TestTrue(TEXT("重启工作板不重用旧授权"), Away && Away->JobId != Probe->JobId)) return true;
            const auto Moving = Board.TryClaim(Away->JobId, First);
            if (!TestTrue(TEXT("广播结束后可重新认领并占位，旧票不能释放新工位"), Moving && Board.TryOccupy(Moving->Claim) &&
                !Board.Release(Held->Claim))) return true;
            const auto Here = First.GetActorLocation();
            First.SetActorLocation(Here + Camp.GetActorUpVector() * 10000.);
            if (!TestTrue(TEXT("工人离开后不能借用玩家位置"),
                GH::Production::WorkOption(&First, J, A::StartRecipe).Status() == R::TooFar &&
                Execute(*Moving) == R::TooFar &&
                J.Revision == Run->Journal && Bag.Revision == Run->Inventory && !Workplace.Order.Id)) return true;
            const auto TempJob = Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("路上只有任务票，不能提前认领或占位"), TempJob &&
                !Board.TryClaim(TempJob->JobId, First) && Board.IsApproaching(*TempJob))) return true;
            First.SetActorLocation(Here);
            const auto TempWork = Board.TryClaim(TempJob->JobId, First);
            if (!TestTrue(TEXT("工人占位后换控"), TempWork && Board.TryOccupy(TempWork->Claim))) return true;
            auto* Temporary = World->SpawnActor<APlayerController>();
            if (!TestNotNull(TEXT("临时控制器"), Temporary)) return true;
            Temporary->Possess(&First);
            Temporary->UnPossess();
            Temporary->Destroy();
            if (!TestTrue(TEXT("工人被短暂接管后释放，旧授权不能恢复"),
                !First.GetController() && First.ControlId() != TempJob->WorkerEpoch.Control &&
                Execute(*TempWork) == R::Stale && Bag.Revision == Run->Inventory && !Workplace.Order.Id)) return true;

            const auto BeforeControl = Owner.Request(A::StartRecipe);
            const auto BeforeTicket = Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("换控前可认领"), BeforeTicket.IsSet())) return true;
            const auto Previous = Board.TryClaim(BeforeTicket->JobId, First);
            if (!TestTrue(TEXT("换控前可占位"), Previous && Board.TryOccupy(Previous->Claim))) return true;
            auto* PC = Owner.Pawn->GetController();
            PC->UnPossess();
            PC->Possess(Owner.Pawn);
            if (!TestTrue(TEXT("同人同角色重新接管，未提交的旧票与迟到开工均无效"),
                Owner.Pawn->ControlId() != BeforeControl.Motion.Control && Owner.Pawn->Actions().Life() == BeforeControl.Motion.Life &&
                !Board.Authorize(BeforeTicket->Employer, First, Camp, A::StartRecipe, SawPlank) &&
                Execute(*Previous) == R::Stale && FGHJourneyService::Decide(Session, BeforeControl) == R::Stale &&
                J.Revision == Run->Journal && Bag.Revision == Run->Inventory && !Workplace.Order.Id)) return true;
            const auto Manual = Owner.Request(A::StartRecipe);
            auto Wrong = Manual;
            Wrong.Motion.Capture(*Observer.Pawn);
            if (!TestTrue(TEXT("不能借另一角色开工"), FGHJourneyService::Decide(Session, Wrong) == R::Stale)) return true;
            Wrong = Manual;
            --Wrong.Motion.Life;
            if (!TestTrue(TEXT("旧生命请求不能开工"), FGHJourneyService::Decide(Session, Wrong) == R::Stale)) return true;

            // 同帧重放有效，三秒完工时原会话仍在线，但回执已过期。
            const auto Job = Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::StartRecipe, SawPlank, 1.);
            if (!TestTrue(TEXT("开工授权绑定会话与工人"), Job && !Board.TryClaim(Job->JobId, Second) &&
                !Board.Revoke(*Observer.Session, Job->JobId))) return true;
            const auto Old = Board.TryClaim(Job->JobId, First);
            if (!TestTrue(TEXT("同一任务不许重复抢占，交还后可换人"), Old &&
                !Board.TryClaim(Job->JobId, First) && !Board.TryClaim(Job->JobId, Second) &&
                Board.TryOccupy(Old->Claim) && Board.Release(Old->Claim) &&
                Board.Reassign(Session, Job->JobId, Second))) return true;
            Run->ExpiringReceipt = Board.TryClaim(Job->JobId, Second);
            const auto& Start = Run->ExpiringReceipt;
            if (!TestTrue(TEXT("旧工人不能释放或提交新认领"), Start && Board.TryOccupy(Start->Claim) &&
                !Board.Release(Old->Claim) && Execute(*Old) == R::Stale)) return true;

            const auto Rival = Board.Authorize(ObserverAuthority, First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("公共营地允许另一会话独立授权"), Rival.IsSet())) return true;
            const auto OtherRevision = Observer.Bag->GetSnapshot().Revision;
            const auto Waiting = Board.TryClaim(Rival->JobId, First);
            if (!TestTrue(TEXT("同一交互位互斥，抢位失败退还认领"), Waiting &&
                !Board.TryOccupy(Waiting->Claim) && !Board.Release(Waiting->Claim))) return true;
            auto Forged = *Start;
            ++Forged.Ticket.PlaceId;
            if (!TestTrue(TEXT("工单号一致也不能替换原授权工位"), Execute(Forged) == R::Stale &&
                !Board.Authorize(FGHActorAuthority(*Owner.Pawn), First, Camp, A::StartRecipe, SawPlank, 30., Forged.Ticket.PlaceId))) return true;
            Forged = *Start;
            ++Forged.Snapshot.PriceVersion;
            if (!TestTrue(TEXT("篡改报价拒绝且不消耗原授权"), Execute(Forged) == R::Stale &&
                J.Revision == Run->Journal && Bag.Revision == Run->Inventory && Bag.Layout.Version == Run->Layout &&
                !Workplace.Order.Id && !Camp.IsOperating())) return true;
            // 沿用真实穿戴回调，确认库存通知期间已能读到工单，且重入不能再次开工。
            auto OriginalWear = MoveTemp(Owner.Bag->WearChanged);
            int32 Notifications = 0;
            bool bCommittedTogether = false;
            TOptional<FWorkTicket> NextOrder;
            Owner.Bag->WearChanged.BindLambda([&](uint8 Worn, bool bPack)
            {
                ++Notifications;
                bCommittedTogether = J.Revision == Run->Journal + 1 && Workplace.Order.Stage == EGHOrder::Running &&
                    Workplace.Order.Id == 1 && Camp.IsOperating() && Bag.Revision == Run->Inventory + 1 &&
                    Bag.Layout.Version == Run->Layout + 1 && Bag.Quantity(Wood) == Run->InitialWood - 2 &&
                    Execute(*Start) == R::Busy;
                NextOrder = Board.Authorize(ObserverAuthority, First, Camp, A::StartRecipe, SawPlank);
                OriginalWear.ExecuteIfBound(Worn, bPack);
            });
            const auto Started = Execute(*Start);
            const auto Replayed = Execute(*Start);
            Owner.Bag->WearChanged = MoveTemp(OriginalWear);
            if (!TestTrue(TEXT("穿戴观察到整笔开工，重放不重复通知"), Notifications == 1 && bCommittedTogether)) return true;
            if (!TestTrue(TEXT("同台争抢只允许一名工人开工，旧票不能趁释放后再扣料"),
                !Board.IsApproaching(*Rival) && FGHProductionService::PerformWork(Rival->JobId, First) == R::Stale &&
                Observer.Bag->GetSnapshot().Revision == OtherRevision && !Observer.Session->State().Production.Places[0].Order.Id &&
                NextOrder && Board.IsApproaching(*NextOrder))) return true;
            if (!TestTrue(TEXT("同帧代工先提交，手动开工与重放不再扣料"), Started == R::Success &&
                FGHJourneyService::Decide(Session, Manual) == R::Stale &&
                Replayed == R::Success && Execute(Forged) == R::Stale && J.Revision == Run->Journal + 1 &&
                Bag.Revision == Run->Inventory + 1 && Bag.Layout.Version == Run->Layout + 1 &&
                Bag.Quantity(Wood) == Run->InitialWood - 2 && !Bag.Quantity(Plank) && Camp.IsOperating() &&
                Workplace.Order.Stage == EGHOrder::Running && Workplace.Order.Id == 1 && Workplace.Order.DefinitionId == SawPlank &&
                Workplace.Order.Consumed(Wood) == 2 && Workplace.Order.Produced(Plank) == 1 && Workplace.Order.DurationMs == 3000 &&
                Workplace.Order.EndTime > World->GetTimeSeconds())) return true;

            PC->UnPossess();
            const auto DuringHandoff = Execute(*Start);
            PC->Possess(Owner.Pawn);
            auto Reissued = *Start;
            Reissued.Ticket.Employer = FGHActorAuthority(*Owner.Pawn);
            if (!TestTrue(TEXT("同会话换控后保留已提交回执，换签不能读回执或再次扣料"),
                DuringHandoff == R::Stale && !Start->Ticket.Employer.Player() &&
                Start->Ticket.Employer.BoundSession() == &Session &&
                Execute(*Start) == R::Success && Execute(Reissued) == R::Stale &&
                Bag.Revision == Run->Inventory + 1 && J.Revision == Run->Journal + 1)) return true;

            const auto Revoked = Board.TryClaim(NextOrder->JobId, First);
            if (!TestTrue(TEXT("提交回调中的新票可占位，撤销后失去提交资格"), Revoked && Board.TryOccupy(Revoked->Claim) &&
                Board.Revoke(*Observer.Session, NextOrder->JobId) && Execute(*Revoked) == R::Stale)) return true;
            const auto Leaving = Board.Authorize(ObserverAuthority, First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("撤销的编号不能重用"), Leaving && Leaving->JobId != NextOrder->JobId)) return true;
            Run->Abandoned = Board.TryClaim(Leaving->JobId, First);
            if (!TestTrue(TEXT("撤销归还交互位"), Run->Abandoned && Board.TryOccupy(Run->Abandoned->Claim))) return true;
            First.Destroy();
            // 销毁释放正在占用的工位。另一份短期授权在真实工单完成前过期。
            const auto Brief = Board.Authorize(ObserverAuthority, Second, Camp, A::StartRecipe, SawPlank, .5);
            if (!TestTrue(TEXT("工人销毁不影响新授权"), Brief.IsSet())) return true;
            Run->Expiring = Board.TryClaim(Brief->JobId, Second);
            if (!TestTrue(TEXT("工人销毁已归还工位"), Run->Expiring && Board.TryOccupy(Run->Expiring->Claim)))
                return true;
            return false;
        }

        if (!TestTrue(TEXT("开工会话与领取工人保持有效"), Run->Owner.Get() == &Session && Run->Second.IsValid()))
            return true;
        if (Workplace.Order.Stage == EGHOrder::Running) return false;
        if (!TestTrue(TEXT("销毁与过期任务不能提交，回执过期不影响完工"), Execute(*Run->Abandoned) == R::Stale &&
            Run->ExpiringReceipt && Execute(*Run->ExpiringReceipt) == R::Stale &&
            Run->Expiring && Execute(*Run->Expiring) == R::Stale && !Board.Release(Run->Expiring->Claim) &&
            Workplace.Order.Stage == EGHOrder::Ready && J.Revision == Run->Journal + 2 && !Camp.IsOperating() &&
            !Bag.Quantity(Plank) && Bag.Revision == Run->Inventory + 1)) return true;

        auto& Worker = *Run->Second.Get();
        const auto ClaimPickup = [&]() -> TOptional<FWorkAssignment>
        {
            const auto Ticket = Board.Authorize(FGHActorAuthority(*Owner.Pawn), Worker, Camp, A::Collect, SawPlank);
            if (!Ticket) return {};
            const auto Job = Board.TryClaim(Ticket->JobId, Worker);
            if (!Job || !Board.TryOccupy(Job->Claim)) return {};
            return Job;
        };
        const auto Stale = ClaimPickup();
        const int32 Capacity = Bag.Limit(Plank);
        if (!TestTrue(TEXT("遗留工位已归还，认领后库存变化不得按旧快照领取"), Stale &&
            ChangePlanks(*Owner.Bag, Capacity) && Execute(*Stale) == R::Stale)) return true;
        const auto Full = ClaimPickup();
        if (!TestTrue(TEXT("满包拒绝只留下回执，保留工单、产量与版本"), Full &&
            Execute(*Full) == R::NoRoom && Execute(*Full) == R::NoRoom && Bag.Quantity(Plank) == Capacity &&
            Bag.Revision == Run->Inventory + 2 && Bag.Layout.Version == Run->Layout + 2 &&
            Workplace.Order.Stage == EGHOrder::Ready && Workplace.Order.Produced(Plank) == 1 && J.Revision == Run->Journal + 2 &&
            ChangePlanks(*Owner.Bag, -Capacity) && Execute(*Full) == R::NoRoom)) return true;

        // 在同一帧按同一份就绪快照竞争。玩家仍经原判定入口，工人另行申请取件授权。
        auto Intent = Owner.Request(A::Collect);
        --Intent.Motion.Life;
        if (!TestTrue(TEXT("旧生命请求不能领取"), FGHJourneyService::Decide(Session, Intent) == R::Stale &&
            Workplace.Order.Stage == EGHOrder::Ready && !Bag.Quantity(Plank))) return true;
        Intent.Motion.Capture(*Owner.Pawn);
        Intent.PlaceId = MAX_int32;
        if (!TestTrue(TEXT("不认识的工位不能回退到营地领取"), FGHJourneyService::Decide(Session, Intent) == R::Stale &&
            Workplace.Order.Stage == EGHOrder::Ready && !Bag.Quantity(Plank))) return true;
        Intent.PlaceId = Workplace.Id;
        const auto Retry = Board.Authorize(FGHActorAuthority(*Owner.Pawn), Worker, Camp, A::Collect, SawPlank);
        if (!TestTrue(TEXT("工人领取后拒绝同帧玩家请求，只交付一份木板"), Retry &&
            FGHProductionService::PerformWork(Retry->JobId, Worker) == R::Success &&
            FGHJourneyService::Decide(Session, Intent) == R::Stale && Workplace.Order.Stage == EGHOrder::Collected &&
            Workplace.Order.Id == 1 && J.Revision == Run->Journal + 3 && Bag.Quantity(Wood) == Run->InitialWood - 2 &&
            Bag.Quantity(Plank) == 1 && Bag.Revision == Run->Inventory + 4 &&
            Bag.Layout.Version == Run->Layout + 4 && !Observer.Session->State().Production.Places[0].Order.Id)) return true;
        Worker.Destroy();
        auto EmptyWorker = *Full;
        EmptyWorker.Ticket.Worker.Reset();
        EmptyWorker.Claim.Worker.Reset();
        if (!TestTrue(TEXT("原工人销毁后仅原凭据能读取满包回执，不能用空引用替代"),
            Execute(*Full) == R::NoRoom && Execute(EmptyWorker) == R::Stale &&
            J.Revision == Run->Journal + 3 && Bag.Quantity(Plank) == 1)) return true;
        UE_LOG(LogTemp, Display, TEXT("ServerWorkBoard OK owner=%d order=1 wood=2 plank=1 retry=1 replay=1 race=1"), Owner.Id);
        // 走换星的会话交接边界。刻意复用相同组件和角色，不依赖清理定时器、工人消失或库存变化。
        Run->First = AtSlot(Camp, 60.);
        if (!TestTrue(TEXT("交接前工人到场"), Run->First.IsValid())) return true;
        const auto Before = Board.Authorize(FGHActorAuthority(*Owner.Pawn), *Run->First.Get(), Camp, A::StartRecipe, SawPlank);
        if (!TestTrue(TEXT("交接前获得授权"), Before.IsSet())) return true;
        const auto Previous = Board.TryClaim(Before->JobId, *Run->First.Get());
        if (!TestTrue(TEXT("交接前工位已占用"), Previous && Board.TryOccupy(Previous->Claim))) return true;
        const auto BeforeHandoff = Owner.Request(A::StartRecipe);
        FGHSessionSnapshot Saved;
        FGHPlayerInventory Stock;
        Session.ReleasePlayer(Saved);
        Owner.Bag->ReleasePlayer(Stock);
        Owner.Restore(Saved, Stock);
        if (!TestTrue(TEXT("交接后旧票不能扣料，已完成回执不跨会话重放"),
            !BeforeHandoff.Motion.Matches(*Owner.Pawn) && BeforeHandoff.Motion.Life == Owner.Pawn->Actions().Life() &&
            FGHJourneyService::Decide(Session, BeforeHandoff) == R::Stale &&
            !Board.Authorize(Before->Employer, *Run->First.Get(), Camp, A::StartRecipe, SawPlank) &&
            Execute(*Previous) == R::Stale && Execute(*Full) == R::Stale && Bag.Revision == Run->Inventory + 4 &&
            J.Revision == Run->Journal + 3 && !Camp.IsOperating())) return true;

        // 同一 H1 账本先走手动生产入口，隔离玩家手势，再恢复快照让客户端发起真实代工。
        const auto Rival = Board.Authorize(FGHActorAuthority(*Owner.Pawn), *Run->First.Get(), Camp, A::StartRecipe, SawPlank);
        if (!TestTrue(TEXT("新会话可以重新派工"), Rival.IsSet())) return true;
        const auto Waiting = Board.TryClaim(Rival->JobId, *Run->First.Get());
        if (!TestTrue(TEXT("认领时工单仍可开工"), Waiting && Board.TryOccupy(Waiting->Claim))) return true;
        const auto Manual = Owner.Request(A::StartRecipe);
        const auto& State = *World->GetGameState<AGHGalaxyGameState>();
        const auto Recipe = GH::Journey::SelectDefinition(State, Manual.Action, SawPlank, Manual.CatalogVersion);
        if (!TestTrue(TEXT("不能把旁观者日志与本人的库存拼成一次开工"),
            FGHProductionService::Execute(Session, {*Owner.Pawn, State, Manual, Observer.Session->State(), Recipe, Rival->Employer})
                == R::Invalid && J.Revision == Run->Journal + 3 && Bag.Revision == Run->Inventory + 4)) return true;
        if (!TestTrue(TEXT("角色和版本未变也不能用交接前的授权手动开工"),
            FGHProductionService::Execute(Session, {*Owner.Pawn, State, Manual, J, Recipe, Before->Employer}) == R::Stale &&
            J.Revision == Run->Journal + 3 && Bag.Revision == Run->Inventory + 4 && !Camp.IsOperating())) return true;
        if (!TestTrue(TEXT("同帧手动先提交，代工失效，只扣一笔并预留交付"),
            FGHProductionService::Execute(Session, {*Owner.Pawn, State, Manual, J, Recipe, Rival->Employer}) == R::Success &&
            Execute(*Waiting) == R::Stale &&
            J.Production.Places[0].Order.Stage == EGHOrder::Running && Reserved(J) && J.Revision == Run->Journal + 4 &&
            Bag.Revision == Run->Inventory + 5 && Bag.Layout.Version == Run->Layout + 5 &&
            Bag.Quantity(Wood) == Run->InitialWood - 4 && Camp.IsOperating())) return true;
        Run->First->Destroy();
        Run->Manual = J.Production.Places[0].Order;
        FGHSessionSnapshot Discard;
        FGHPlayerInventory Inventory;
        Session.ReleasePlayer(Discard);
        Owner.Bag->ReleasePlayer(Inventory);
        auto& Farm = Saved.Journal.Production.Farm;
        Farm.Field.bBuilt = Farm.bHired = true;
        Farm.ChangedAt = 1;
        Farm.MaterialLimit = Stock.Snapshot.MaterialLimit;
        Owner.Restore(MoveTemp(Saved), MoveTemp(Stock));
        TestTrue(TEXT("还原同一快照后手动开工请求失效，代工需要重新捕获角色"),
            !Manual.Motion.Matches(*Owner.Pawn) && FGHJourneyService::Decide(Session, Manual) == R::Stale &&
            Owner.Request(A::StartRecipe).Motion.Matches(*Owner.Pawn) && !Camp.IsOperating() &&
            J.Revision == Run->Journal + 3 && Bag.Revision == Run->Inventory + 4);
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkTransferTest, "GalaxyHaven.Server.WorkTransfer",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWorkTransferTest::RunTest(const FString&)
{
    using namespace GH::WorkTests;
    if (!GH::PlayerTests::HasIsolatedSave()) return false;

    struct FTransfer
    {
        double Start = FPlatformTime::Seconds();
        TWeakObjectPtr<AGHPlanetCharacter> Worker;
        TOptional<FWorkAssignment> Started, Pending;
        int32 InitialWood = 0;
        ~FTransfer() { if (Worker.IsValid()) Worker->Destroy(); }
    };
    const auto Run = MakeShared<FTransfer>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 150.)
        {
            AddError(TEXT("等待主星工单完工或跨星交接超时"));
            return true;
        }
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            auto* World = Context.World();
            if (!World || World->GetNetMode() != NM_DedicatedServer) continue;
            auto* PC = World->GetFirstPlayerController();
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Session = GH::Players::FindOnlineSession(Pawn, World);
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Session || !Game) continue;
            const auto& Planet = Game->GetChart().Generation.PlanetId;
            if (Planet != (Run->Pending ? TEXT("A1") : TEXT("C"))) continue;
            const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
            if (!TestNotNull(TEXT("跨星角色持有背包"), Bag)) return true;
            const auto& Stock = Bag->GetSnapshot();
            const auto& J = Session->State();
            if (Run->Pending)
            {
                const auto& Away = J.Production.Away;
                if (!TestTrue(TEXT("新星会话保留主星成品预留，仅扣一次原料"),
                    Session != Run->Pending->Ticket.Employer.Session.Get() && Away.Num() == 1 &&
                    Away[0].Id == Run->Pending->Ticket.OrderId && Away[0].Stage == EGHOrder::Ready &&
                    Stock.Quantity(Wood) == Run->InitialWood - 2 && !Stock.Quantity(Plank))) return true;
                const auto Before = Stock;
                const auto Journal = J;
                for (const auto* Old : {&Run->Started.GetValue(), &Run->Pending.GetValue()})
                {
                    TestTrue(TEXT("跨星后旧开工回执和待领取票均失效"), Execute(*Old) == R::Stale);
                    auto Rebound = *Old;
                    Rebound.Ticket.Employer = FGHActorAuthority(*Pawn);
                    TestTrue(TEXT("替换雇主会话也不能使用旧票"), Execute(Rebound) == R::Stale);
                }
                TestTrue(TEXT("跨星拒绝不改变库存、工单或日志"),
                    FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Before, &Stock, 0) &&
                    FGHJournal::StaticStruct()->CompareScriptStruct(&Journal, &J, 0));
                return true;
            }
            auto* Camp = AGHFieldStation::StationAt(*World, EGHStationSite::Service);
            auto* Target = Run->Started ? AGHFieldStation::StationAt(*World, EGHStationSite::Port) : Camp;
            if (!Camp || !Target || !Pawn->Actions().Allows(EGHMotion::Interact)) return false;
            if (!GH::PlayerTests::ReachStation(*Pawn, *Target)) return false;
            if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
            if (!Run->Started)
            {
                Session->EnterCamp(*Camp);
                Run->Worker = AtSlot(*Camp, 60.);
                Run->InitialWood = Stock.Quantity(Wood);
            }
            else if (J.Production.Places[0].Order.Stage == EGHOrder::Running) return false;
            auto* System = World->GetSubsystem<UGHWorkSubsystem>();
            auto* Worker = Run->Worker.Get();
            if (!TestTrue(TEXT("主星工作板和工人就绪"), System && Worker && Camp->InReach(*Worker))) return true;
            auto& Board = System->Board();
            const auto Ticket = Board.Authorize(FGHActorAuthority(*Pawn), *Worker, *Camp, Run->Started ? A::Collect : A::StartRecipe,
                SawPlank, 180.);
            if (!TestTrue(TEXT("主星签发工作票"), Ticket.IsSet())) return true;
            auto& Job = Run->Started ? Run->Pending : Run->Started;
            Job = Board.TryClaim(Ticket->JobId, *Worker);
            if (!TestTrue(TEXT("主星工人认领并占位"), Job && Board.TryOccupy(Job->Claim))) return true;
            if (!Run->Pending)
                return !TestTrue(TEXT("主星开工扣料"), Execute(*Job) == R::Success &&
                    Stock.Quantity(Wood) == Run->InitialWood - 2);
            auto* Travel = PC->FindComponentByClass<UGHPlanetTravel>();
            if (!TestTrue(TEXT("出发前开工可重放，成品尚未领取"), Travel && Execute(*Run->Started) == R::Success &&
                Job->Snapshot.OrderStage == EGHOrder::Ready && !Stock.Quantity(Plank))) return true;
            FGHFlightPlan Plan;
            Plan.Quantity = GH::Transit::Payload(Stock, J);
            // 候船短于五秒认领期，实际离港、存档和新星登录仍由正式交接处理。
            Travel->ScheduleDeparture(FGHActorAuthority(*Pawn), TEXT("A1"), Plan, 1);
            return !TestTrue(TEXT("已进入跨星候船"), Travel->IsBoarding());
        }
        return false;
    }));
    return true;
}
#endif
