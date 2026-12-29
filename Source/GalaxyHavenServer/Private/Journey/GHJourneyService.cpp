#include "Journey/GHJourneyService.h"
#include "Players/GHPlayerTransactions.h"
#include "Action/GHMotionCommands.h"
#include "Production/GHProductionService.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult FGHJourneyService::Decide(UGHPlayerSession& Session, const FGHJourneyRequest& Request)
{
    using namespace GH::Journey::Server;
    auto* PC = Cast<APlayerController>(Session.GetOwner());
    auto* Player = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    UWorld* World = Session.GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!Session.IsBound() || !Player || Player->GetController() != PC || !State || !State->Home().Scene() ||
        !State->Home().Scene()->IsReady() || !Player->HasAuthority() ||
        World->GetNetMode() != NM_DedicatedServer) return EGHResult::Invalid;

    const auto Kind = Route(Request.Action);
    if (Kind == ERoute::Invalid) return EGHResult::Invalid;
    FContext Context{*Player, *State, Request, Session.State(), {}};
    // 近战在处理器内拒绝非法目录字段，确保匹配的松键仍会消费当次按压。
    if (Kind != ERoute::Melee)
    {
        if (Kind != ERoute::StockCraft && Request.Stock != FGHStockCraftIntent{}) return EGHResult::Invalid;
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
    switch (Kind)
    {
    case ERoute::Melee: return GH::Combat::HandleMelee(*Player, Request, Camp);
    case ERoute::Training: return GH::Combat::HandleTraining(*Player, Request.Action, Request.Motion, Camp);
    case ERoute::Mount: return GH::Mount::HandleRide(*Player, Request.Action, Camp);
    case ERoute::Skill: return GH::Skills::HandleDash(*Player, Request.Motion, Request.DefinitionId, Session.State().Skills);
    default: break;
    }

    const auto Result = Kind == ERoute::Production
        ? FGHProductionService::Execute(Session, Context)
        : FGHPlayerTransactions::Execute(Session, Kind, Context);
    if (Result == EGHResult::Success && IsValid(Camp)) ShowWorkGesture(*Player, *Camp, Request.Action);
    return Result;
}
