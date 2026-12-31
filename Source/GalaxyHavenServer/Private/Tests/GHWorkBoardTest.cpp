#include "AI/GHWorkBoard.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWorkApproach.h"
#include "Data/GHOfferCatalog.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Production/GHProductionPlans.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Journey/GHJourneyService.h"
#include "Production/GHProductionService.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "SmartObjectComponent.h"
#include "SmartObjectSubsystem.h"
#include "Tests/AutomationCommon.h"

namespace GH::WorkTests
{
    using A = EGHAction;
    using R = EGHResult;
    using namespace GH::Inventory;
    constexpr int32 SawPlank = 2001;

    struct FParticipant
    {
        int32 Id;
        AGHPlanetCharacter* Pawn;
        UGHPlayerSession* Session;
        UGHInventoryComponent* Bag;
    };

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
        TOptional<FWorkAssignment> Abandoned;
        TOptional<FWorkAssignment> Expiring;
        FGHProductionOrder Planned;
        bool bCancelled = false, bWalking = false, bArrived = false;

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
        auto& Session = *Owner.Session;
        const auto& J = Session.State();
        const auto& Workplace = J.Production.Places.Last();
        const auto& Bag = Owner.Bag->GetSnapshot();
        auto& Camp = *J.Camp.Get();
        auto* Subsystem = World->GetSubsystem<UGHWorkSubsystem>();
        if (!TestTrue(TEXT("玩家共享营地，工单各自独立"), Subsystem && !Workplace.Station &&
            Observer.Session->State().Camp == &Camp && !Observer.Session->State().Production.Places[0].Order.Id)) return true;
        auto& Board = Subsystem->Board();
        if (Run->Planned.Id)
        {
            const auto& Order = Workplace.Order;
            for (auto* Worker : TActorRange<AGHPlanetCharacter>(World))
            {
                if (!Worker->FindComponentByClass<UGHWorkApproach>()) continue;
                if (!TestTrue(TEXT("临时农工无控制器和玩家资产"), !Worker->GetController() &&
                    !UGHInventoryComponent::ForPlayer(*Worker) && !Worker->HasSkill(3001))) return true;
                if (Order.Id == 1)
                {
                    if (!TestTrue(TEXT("移动中未提前扣料或开工"), !Camp.IsOperating() &&
                        Bag.Revision == Run->Inventory + 4 && Bag.Quantity(Wood) == Run->InitialWood - 2)) return true;
                    if (!Run->bCancelled)
                    {
                        Run->bCancelled = true;
                        Worker->Destroy();
                        return false;
                    }
                    Run->bWalking |= Worker->GetVelocity().SizeSquared() > 100. && !FGHWorkSlots::Arrived(Camp, *Worker);
                }
                else if (!Run->bArrived)
                {
                    Run->bArrived = FGHWorkSlots::Arrived(Camp, *Worker);
                    Worker->Destroy(); // 已提交后工人消失，完工仍归原计时器。
                }
            }
            if (Order.Stage != EGHOrder::Ready) return false;
            TestTrue(TEXT("代工重试仅提交一次，工时、材料及产出与手动试算一致"),
                Run->bCancelled && Run->bWalking && Run->bArrived && Order.Id == Run->Planned.Id &&
                Order.DurationMs == Run->Planned.DurationMs && Order.Inputs == Run->Planned.Inputs &&
                Order.Outputs == Run->Planned.Outputs && J.Revision == Run->Journal + 5 &&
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
                !Board.Authorize(Session, *Owner.Pawn, Camp, A::StartRecipe, SawPlank) &&
                !Board.Authorize(Session, First, Camp, A::Harvest, SawPlank))) return true;

            const auto Probe = Board.Authorize(Session, First, Camp, A::StartRecipe, SawPlank);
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
                if (Event.Reason != ESmartObjectChangeReason::OnReleased || !Ticket.Session.IsValid() ||
                    !Ticket.Worker.IsValid() || !Ticket.Station.IsValid()) return;
                auto& Work = Subsystem->Board();
                if (!Work.Revoke(*Ticket.Session.Get(), Ticket.JobId)) return;
                const auto Next = Work.Authorize(*Ticket.Session.Get(), *Ticket.Worker.Get(),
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
            First.SetActorLocation(Here);

            const auto Job = Board.Authorize(Session, First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("开工授权绑定会话与工人"), Job && !Board.TryClaim(Job->JobId, Second) &&
                !Board.Revoke(*Observer.Session, Job->JobId))) return true;
            const auto Old = Board.TryClaim(Job->JobId, First);
            if (!TestTrue(TEXT("同一任务不许重复抢占，交还后可换人"), Old &&
                !Board.TryClaim(Job->JobId, First) && !Board.TryClaim(Job->JobId, Second) &&
                Board.TryOccupy(Old->Claim) && Board.Release(Old->Claim) &&
                Board.Reassign(Session, Job->JobId, Second))) return true;
            const auto Start = Board.TryClaim(Job->JobId, Second);
            if (!TestTrue(TEXT("旧工人不能释放或提交新认领"), Start && Board.TryOccupy(Start->Claim) &&
                !Board.Release(Old->Claim) && Execute(*Old) == R::Stale)) return true;

            const auto Rival = Board.Authorize(*Observer.Session, First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("公共营地允许另一会话独立授权"), Rival.IsSet())) return true;
            const auto Waiting = Board.TryClaim(Rival->JobId, First);
            if (!TestTrue(TEXT("同一交互位互斥，抢位失败退还认领"), Waiting &&
                !Board.TryOccupy(Waiting->Claim) && !Board.Release(Waiting->Claim))) return true;
            auto Forged = *Start;
            ++Forged.Ticket.PlaceId;
            if (!TestTrue(TEXT("工单号一致也不能替换原授权工位"), Execute(Forged) == R::Stale &&
                !Board.Authorize(Session, First, Camp, A::StartRecipe, SawPlank, 30., Forged.Ticket.PlaceId))) return true;
            Forged = *Start;
            ++Forged.Snapshot.PriceVersion;
            if (!TestTrue(TEXT("篡改报价拒绝且不消耗原授权"), Execute(Forged) == R::Stale &&
                J.Revision == Run->Journal && Bag.Revision == Run->Inventory && Bag.Layout.Version == Run->Layout &&
                !Workplace.Order.Id && !Camp.IsOperating())) return true;
            // 沿用真实穿戴回调，确认库存通知期间已能读到工单，且重入不能再次开工。
            auto OriginalWear = MoveTemp(Owner.Bag->WearChanged);
            int32 Notifications = 0;
            bool bCommittedTogether = false;
            Owner.Bag->WearChanged.BindLambda([&](uint8 Worn, bool bPack)
            {
                ++Notifications;
                bCommittedTogether = J.Revision == Run->Journal + 1 && Workplace.Order.Stage == EGHOrder::Running &&
                    Workplace.Order.Id == 1 && Camp.IsOperating() && Bag.Revision == Run->Inventory + 1 &&
                    Bag.Layout.Version == Run->Layout + 1 && Bag.Quantity(Wood) == Run->InitialWood - 2 &&
                    Execute(*Start) == R::Busy;
                OriginalWear.ExecuteIfBound(Worn, bPack);
            });
            const auto Started = Execute(*Start);
            const auto Replayed = Execute(*Start);
            Owner.Bag->WearChanged = MoveTemp(OriginalWear);
            if (!TestTrue(TEXT("穿戴观察到整笔开工，重放不重复通知"), Notifications == 1 && bCommittedTogether)) return true;
            if (!TestTrue(TEXT("重复提交只扣一次，开工锁定材料与时长"), Started == R::Success &&
                Replayed == R::Success && Execute(Forged) == R::Stale && J.Revision == Run->Journal + 1 &&
                Bag.Revision == Run->Inventory + 1 && Bag.Layout.Version == Run->Layout + 1 &&
                Bag.Quantity(Wood) == Run->InitialWood - 2 && !Bag.Quantity(Plank) && Camp.IsOperating() &&
                Workplace.Order.Stage == EGHOrder::Running && Workplace.Order.Id == 1 && Workplace.Order.DefinitionId == SawPlank &&
                Workplace.Order.Consumed(Wood) == 2 && Workplace.Order.Produced(Plank) == 1 && Workplace.Order.DurationMs == 3000 &&
                Workplace.Order.EndTime > World->GetTimeSeconds())) return true;

            const auto Revoked = Board.TryClaim(Rival->JobId, First);
            if (!TestTrue(TEXT("开工已释放工位，撤权后失去提交权限"), Revoked && Board.TryOccupy(Revoked->Claim) &&
                Board.Revoke(*Observer.Session, Rival->JobId) && Execute(*Revoked) == R::Stale)) return true;
            const auto Leaving = Board.Authorize(*Observer.Session, First, Camp, A::StartRecipe, SawPlank);
            if (!TestTrue(TEXT("撤销的编号不能重用"), Leaving && Leaving->JobId != Rival->JobId)) return true;
            Run->Abandoned = Board.TryClaim(Leaving->JobId, First);
            if (!TestTrue(TEXT("撤销归还交互位"), Run->Abandoned && Board.TryOccupy(Run->Abandoned->Claim))) return true;
            First.Destroy();
            // 销毁释放正在占用的工位。另一份短期授权在真实工单完成前过期。
            const auto Brief = Board.Authorize(*Observer.Session, Second, Camp, A::StartRecipe, SawPlank, .5);
            if (!TestTrue(TEXT("工人销毁不影响新授权"), Brief.IsSet())) return true;
            Run->Expiring = Board.TryClaim(Brief->JobId, Second);
            if (!TestTrue(TEXT("工人销毁已归还工位"), Run->Expiring && Board.TryOccupy(Run->Expiring->Claim)))
                return true;
            return false;
        }

        if (!TestTrue(TEXT("开工会话与领取工人保持有效"), Run->Owner.Get() == &Session && Run->Second.IsValid()))
            return true;
        if (Workplace.Order.Stage == EGHOrder::Running) return false;
        if (!TestTrue(TEXT("销毁与过期任务不能提交，原工单按真实时钟完工"), Execute(*Run->Abandoned) == R::Stale &&
            Run->Expiring && Execute(*Run->Expiring) == R::Stale && !Board.Release(Run->Expiring->Claim) &&
            Workplace.Order.Stage == EGHOrder::Ready && J.Revision == Run->Journal + 2 && !Camp.IsOperating() &&
            !Bag.Quantity(Plank) && Bag.Revision == Run->Inventory + 1)) return true;

        auto& Worker = *Run->Second.Get();
        const auto ClaimPickup = [&]() -> TOptional<FWorkAssignment>
        {
            const auto Ticket = Board.Authorize(Session, Worker, Camp, A::Collect, SawPlank);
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
        FGHJourneyRequest Intent;
        Intent.Action = A::Collect;
        Intent.Journal = J.Revision;
        Intent.OrderId = Workplace.Order.Id;
        Intent.OrderStage = Workplace.Order.Stage;
        Intent.Inventory = Bag.Revision;
        Intent.Layout = Bag.Layout.Version;
        Intent.PlaceId = MAX_int32;
        if (!TestTrue(TEXT("不认识的工位不能回退到营地领取"), FGHJourneyService::Decide(Session, Intent) == R::Stale &&
            Workplace.Order.Stage == EGHOrder::Ready && !Bag.Quantity(Plank))) return true;
        Intent.PlaceId = Workplace.Id;
        const auto Retry = Board.Authorize(Session, Worker, Camp, A::Collect, SawPlank);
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
        // H1 仅在开发测试可用。通过会话快照注入已雇农工，不改变正式租约或支付规则。
        auto Next = Bag;
        Run->Planned = Workplace.Order;
        const auto* Line = GH::Offers::ResolveDefinition(A::StartRecipe, SawPlank, World);
        if (!TestTrue(TEXT("同初始账本手动开工试算"), GH::Production::PlanOrder(
            A::StartRecipe, Line, 0, Next, Run->Planned, World) == R::Success)) return true;
        FGHSessionSnapshot Saved;
        Session.ReleasePlayer(Saved);
        auto& Farm = Saved.Journal.Production.Farm;
        Farm.Field.bBuilt = Farm.bHired = true;
        Farm.ChangedAt = 1;
        Farm.MaterialLimit = Bag.MaterialLimit;
        Session.RestorePlayer(MoveTemp(Saved));
        return false;
    }));
    return true;
}
#endif
