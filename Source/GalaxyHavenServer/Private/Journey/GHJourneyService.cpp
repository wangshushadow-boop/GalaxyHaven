#include "Journey/GHJourneyService.h"
#include "AI/GHWorkBoard.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Home/GHHome.h"
#include "Journey/GHJourneyHandlers.h"
#include "Action/GHMotionCommands.h"
#include "Production/GHProductionService.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    // 同步裁决和代工完成共用提交点。处理器和保存回调都可能触发会话交接。
    bool CommitJourney(UGHJourney& Journey, UGHPlayerSession* Session, uint32 Binding)
    {
        const auto Current = [&] { return Session && Journey.BoundSession() == Session && Session->BindingId() == Binding; };
        return Current() && GH::Players::CommitCharacter(Journey.GetOwner()) && Current();
    }
}

TOptional<EGHResult> FGHJourneyService::Submit(UGHJourney& Journey, const FGHJourneyRequest& Request)
{
    auto* Session = Journey.BoundSession();
    if (!Session) return {};
    const auto Binding = Session->BindingId();
    const auto Result = Decide(*Session, Request);
    if (Journey.HasPendingWork(Request.Id) || !CommitJourney(Journey, Session, Binding)) return {};
    return Result;
}

void FGHJourneyService::FinishWork(UGHJourney& Journey, const FWorkTicket& Ticket, int32 Id, EGHResult Result)
{
    if (Journey.HasPendingWork(Id) && CommitJourney(Journey, Ticket.Session.Get(), Ticket.Binding))
        Journey.PublishWorkReceipt(Id, Result);
}

EGHResult FGHJourneyService::Decide(UGHPlayerSession& Session, const FGHJourneyRequest& Request)
{
    using namespace GH::Journey::Server;
    auto* PC = Cast<APlayerController>(Session.GetOwner());
    auto* Player = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    UWorld* World = Session.GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!Session.IsBound() || !Player || Player->GetController() != PC || !State || !State->Planet().Scene() ||
        !State->Planet().Scene()->IsReady() || !Player->HasAuthority() ||
        World->GetNetMode() != NM_DedicatedServer) return EGHResult::Invalid;

    if (!Request.Motion.Matches(*Player)) return EGHResult::Stale;
    if (!GH::Home::Allowed(*PC, EGHHomeRight::Visit)) return EGHResult::Blocked;
    const auto Kind = Route(Request.Action);
    if (Kind == ERoute::Invalid) return EGHResult::Invalid;
    if (!GH::Journey::StationAllows(GH::Planet::Role(*World), Request.Action, Request.DefinitionId))
        return EGHResult::Blocked;
    FContext Context{*Player, *State, Request, Session.State(), {}};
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
        if (Result == EGHResult::Success && Opened) Session.EnterCamp(*Opened);
        return Result;
    }

    auto* Camp = Session.State().Camp.Get();
    const auto Binding = Session.BindingId();
    EGHResult Result;
    switch (Kind)
    {
    case ERoute::Encounter: return GH::Combat::HandleHunt(Context);
    case ERoute::Melee: return GH::Combat::HandleMelee(*Player, Request);
    case ERoute::Training: return GH::Combat::HandleTraining(*Player, Request.Action, Request.Motion, Camp);
    case ERoute::Mount: return GH::Mount::HandleRide(*Player, Request.Action, Camp);
    case ERoute::Skill: return GH::Skills::HandleDash(*Player, Request.DefinitionId, Session.State().Skills);
    case ERoute::Learning: Result = GH::Skills::Purchase(Session, Context); break;
    case ERoute::Quest: Result = GH::Quests::HandleQuest(Session, Context); break;
    case ERoute::Trade: Result = GH::Economy::Trade(Session, Context); break;
    case ERoute::Reward: Result = GH::Rewards::Collect(Session, Context); break;
    case ERoute::Resource: Result = GH::Resource::Gather(Session, Context); break;
    case ERoute::Craft: Result = GH::Production::CraftRecipe(Session, Context); break;
    case ERoute::Equipment: Result = GH::Inventory::Equip(Session, Context); break;
    case ERoute::StockCraft: Result = GH::Production::CraftStock(Session, Context); break;
    case ERoute::Production: Result = FGHProductionService::Execute(Session, Context); break;
    default: return EGHResult::Invalid;
    }
    if (Result == EGHResult::Success && IsValid(Camp) && IsValid(Player) && Binding == Session.BindingId() &&
        Request.Motion.Matches(*Player)) GH::Action::ShowWorkGesture(*Player, *Camp, Request.Action);
    return Result;
}
