#include "Journey/GHJourneyService.h"
#include "AI/GHWorkApproach.h"
#include "Inventory/GHInventoryComponent.h"
#include "Action/GHPlayerTransactions.h"
#include "Production/GHProductionPlans.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Home/GHHome.h"
#include "Journey/GHJourneyHandlers.h"
#include "Action/GHMotionCommands.h"
#include "Production/GHProductionService.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    // 同步裁决和代工完成共用提交点。处理器和保存回调都可能触发会话交接。
    bool CommitJourney(UGHJourney& Journey, const FGHActorAuthority& Authority)
    {
        const auto Current = [&]
        {
            auto* Session = Authority.BoundSession();
            return Session && IsValid(&Journey) && Journey.BoundSession() == Session;
        };
        return Current() && GH::Players::CommitCharacter(Authority) && Current();
    }
}

TOptional<EGHResult> FGHJourneyService::Submit(UGHJourney& Journey, const FGHJourneyRequest& Request)
{
    auto* Session = Journey.BoundSession();
    if (!Session) return {};
    const FGHActorAuthority Authority(Request.Motion, *Session);
    const auto Result = Decide(Authority, Request);
    if (Journey.HasPendingWork(Request.Id)) return {};
    // 落盘失败会断开角色。仍返回失败结果，避免客户端一直等回执。
    if (!CommitJourney(Journey, Authority)) return EGHResult::Invalid;
    return Result;
}

EGHResult FGHJourneyService::Decide(const FGHActorAuthority& Authority, const FGHJourneyRequest& Request)
{
    using namespace GH::Journey::Server;
    auto* Bound = Authority.BoundSession();
    if (!Bound) return EGHResult::Invalid;
    auto& Session = *Bound;
    auto* PC = Cast<APlayerController>(Session.GetOwner());
    UWorld* World = Session.GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!State || !State->Planet().Scene() || !State->Planet().Scene()->IsReady() ||
        World->GetNetMode() != NM_DedicatedServer) return EGHResult::Invalid;

    auto* Player = Authority.Player();
    if (!Player) return FGHActorIntent::From(PC).Source.IsValid() ? EGHResult::Stale : EGHResult::Invalid;
    if (!Player->HasAuthority()) return EGHResult::Invalid;
    if (!GH::Home::Allowed(*PC, EGHHomeRight::Visit)) return EGHResult::Blocked;
    const auto Kind = Route(Request.Action);
    if (Kind == ERoute::Invalid) return EGHResult::Invalid;
    if (!GH::Journey::StationAllows(GH::Planet::Role(*World), Request.Action, Request.DefinitionId))
        return EGHResult::Blocked;
    FContext Context{*Player, *State, Request, Session.State(), {}, Authority};
    // 近战在处理器内拒绝非法目录字段，确保匹配的松键仍会消费当次按压。
    if (Kind != ERoute::Melee)
    {
        if (Kind == ERoute::Equipment ? Request.EquipmentSlot < 0 : Request.EquipmentSlot != INDEX_NONE)
            return EGHResult::Invalid;
        if (Kind != ERoute::StockCraft && Request.Stock != FGHStockCraftIntent{}) return EGHResult::Invalid;
        if (Kind != ERoute::Production && Request.PlaceId) return EGHResult::Invalid;
        Context.Selection = GH::Journey::SelectDefinition(*State, Request.Action, Request.DefinitionId, Request.CatalogVersion);
        if (Context.Selection.Result != EGHResult::Success) return Context.Selection.Result;
    }
    if (Kind == ERoute::Camp)
    {
        AGHFieldStation* Opened = nullptr;
        const auto Result = CampAction(Context, Opened);
        if (Result == EGHResult::Success && Opened)
        {
            if (Authority.Player() != Player || !IsValid(Opened)) return EGHResult::Stale;
            Session.EnterCamp(*Opened);
        }
        return Result;
    }

    auto* Camp = Session.State().Camp.Get();
    EGHResult Result;
    switch (Kind)
    {
    case ERoute::Encounter: return GH::Combat::HandleHunt(Context);
    case ERoute::Melee: return GH::Combat::HandleMelee(Context);
    case ERoute::Training: return GH::Combat::HandleTraining(Context);
    case ERoute::Mount: return GH::Mount::HandleRide(*Player, Request.Action, Camp);
    case ERoute::Skill: return GH::Skills::HandleDash(Context);
    case ERoute::Learning: Result = GH::Skills::Purchase(Session, Context); break;
    case ERoute::Quest: Result = GH::Quests::HandleQuest(Session, Context); break;
    case ERoute::Trade: Result = GH::Economy::Trade(Session, Context); break;
    case ERoute::Reward: Result = GH::Rewards::Collect(Session, Context); break;
    case ERoute::Resource: Result = GH::Resource::Gather(Session, Context); break;
    case ERoute::Craft: Result = GH::Production::CraftRecipe(Session, Context); break;
    case ERoute::Equipment: return GH::Inventory::Equip(Context);
    case ERoute::StockCraft: Result = GH::Production::CraftStock(Session, Context); break;
    case ERoute::Production:
        if (Context.Journal.Production.Farm.bHired && !Request.PlaceId && Request.Action == EGHAction::StartRecipe &&
            GH::Planet::IsHome(State->Planet().Role())) return DispatchWork(Session, Context);
        Result = FGHProductionService::Execute(Session, Context);
        break;
    default: return EGHResult::Invalid;
    }
    if (Result == EGHResult::Success && IsValid(Camp) && Authority.Player() == Player)
        GH::Action::ShowWorkGesture(*Player, *Camp, Request.Action);
    return Result;
}

// 派发方持有玩家请求。工人只报告到站或中断，生产服务只对已认领的工作负责。
EGHResult FGHJourneyService::DispatchWork(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    using R = EGHResult;
    auto* Inventory = UGHInventoryComponent::ForPlayer(C.Player);
    if (!Inventory || Inventory->GetOwner() != Session.GetOwner()) return R::Invalid;
    const auto Checked = GH::Players::CheckTransaction(C, &Inventory->GetSnapshot(), true);
    if (Checked != R::Success) return Checked == R::TooFar ? R::Blocked : Checked;
    auto* Board = FGHWorkBoard::Find(Session.GetWorld());
    auto* Station = C.Journal.Camp.Get();
    const auto& Intent = C.Intent;
    if (!Board || !GH::Home::Allowed(C.Player, EGHHomeRight::Manage)) return R::Blocked;
    const auto& Order = C.Journal.Production.Places[0].Order;
    if (Order.Id != Intent.OrderId || Order.Stage != Intent.OrderStage) return R::Stale;
    if (!GH::Production::CanStartOrder(Order)) return R::Busy;
    auto* Journey = Session.GetOwner()->FindComponentByClass<UGHJourney>();
    if (!Journey || Journey->HasPendingWork()) return R::Busy;
    GH::AI::FWorkRoute Route;
    auto* Worker = Route.Spawn(*Station);
    if (!IsValid(Worker)) return R::NotReady;

    // 生成和注册都可能触发回调。只能使用请求携带的原授权和报价，不能就地换签。
    const auto Status = C.Journal.Camp == Station && UGHInventoryComponent::ForPlayer(C.Player) == Inventory ?
        GH::Players::CheckTransaction(C, &Inventory->GetSnapshot(), true) : R::Stale;
    if (Status == R::Success && IsValid(Worker))
    {
        const FWorkSnapshot Expected{Intent.Journal, Intent.Inventory, Intent.Layout, Intent.OrderId,
            Intent.OrderStage, Intent.CatalogVersion, Intent.PriceVersion};
        const auto Ticket = Board->Authorize(C.Authority, *Worker, *Station, Intent.Action, Intent.DefinitionId,
            FWorkTicket::LifetimeSeconds, 0, &Expected);
        auto* Walk = Ticket ? UGHWorkApproach::Start(*Ticket, Route) : nullptr;
        if (Walk && IsValid(Journey) && Journey->BoundSession() == &Session && Journey->DeferWork(Intent))
        {
            Walk->OnFinished.BindWeakLambda(Journey, [Journey, Id = Intent.Id](const FWorkTicket& Work, AGHPlanetCharacter* Arrived)
            {
                if (!Journey->HasPendingWork(Id) || Work.Employer.BoundSession() != Journey->BoundSession()) return false;
                const auto Result = Arrived ? FGHProductionService::PerformWork(Work.JobId, *Arrived) : R::Stale;
                Journey->PublishWorkReceipt(Id, CommitJourney(*Journey, Work.Employer) ? Result : R::Invalid);
                return Result == R::Success;
            });
            return R::Busy;
        }
        if (Ticket) Board->Revoke(Session, Ticket->JobId);
    }
    if (IsValid(Worker) && !Worker->GetController()) Worker->Destroy();
    return Status == R::Success ? R::Blocked : Status;
}
