#include "Journey/GHJourneyService.h"
#include "Journey/GHJourneyHandlers.h"
#include "Journey/GHJourneyPlans.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult FGHJourneyService::Decide(UGHJourney& Session, const FGHJourneyRequest& Request)
{
    using namespace GH::Journey::Server;
    auto* PC = Cast<APlayerController>(Session.GetOwner());
    auto* Player = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    UWorld* World = Session.GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!Player || Player->GetController() != PC || !State || !State->Home().Scene() ||
        !State->Home().Scene()->IsReady() || !Player->HasAuthority() ||
        World->GetNetMode() != NM_DedicatedServer) return EGHResult::Invalid;

    const auto Kind = Route(Request.Action);
    if (Kind == ERoute::Invalid) return EGHResult::Invalid;
    FContext Context{*Player, *State, Request, Session.Journal, {}};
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
        if (Result == EGHResult::Success && Opened && Session.Journal.Camp != Opened)
        {
            Session.Journal.Camp = Opened;
            ++Session.Journal.Revision;
            Session.Journal.FacilityChanged = Session.Journal.Revision;
        }
        return Result;
    }

    if (!IsTransaction(Kind))
        return ExecuteMotion(Kind, *Player, Request, Session.Journal.Camp, Session.Journal.Skills);
    if (Request.Action == EGHAction::Loot && !Session.Rewards.CanCollect(Session.Journal.Loot))
        return EGHResult::NotReady;

    FChange Change;
    const auto Result = Plan(Kind, Context, Change);
    if (Result != EGHResult::Success) return Result;
    const auto Committed = Commit(Session, Context, Change);
    if (Committed == EGHResult::Success) ShowWorkGesture(*Player, *Session.Journal.Camp, Request.Action);
    return Committed;
}

EGHResult FGHJourneyService::CommitOrder(UGHJourney& Session, UGHInventoryComponent& Inventory,
    FGHInventorySnapshot&& Bag, FGHProductionOrder&& Order, int32 ExpectedInventory, int32 ExpectedLayout)
{
    // 玩家和工人竞争同一份库存。只有库存提交成功者才能发布工单并更新设施计时。
    if (!Inventory.CommitSnapshot(MoveTemp(Bag), ExpectedInventory, ExpectedLayout)) return EGHResult::Stale;
    auto& J = Session.Journal;
    ++J.Revision;
    J.Order = MoveTemp(Order);
    Session.Production.Commit(Session);
    return EGHResult::Success;
}

EGHResult FGHJourneyService::Commit(UGHJourney& Session, const GH::Journey::Server::FContext& Context,
    GH::Journey::Server::FChange& Change)
{
    const auto& Intent = Context.Intent;
    if (Change.Order)
        return CommitOrder(Session, *Change.Inventory, MoveTemp(*Change.Bag), MoveTemp(*Change.Order),
            Intent.Inventory, Intent.Layout);

    auto& Player = Context.Player;
    auto& J = Session.Journal;

    // 授予技能和生成设施是两种互斥的前置操作。库存拒绝时不得留下设施。
    if (Change.Skills && (Change.Bag || Change.Mill || !Player.LearnDash(Intent.DefinitionId)))
        return EGHResult::Blocked;
    AGHFieldStation* Mill = nullptr;
    if (Change.Mill)
    {
        auto& Site = *Change.Mill;
        Mill = Player.GetWorld()->SpawnActor<AGHFieldStation>(Site.Transform.GetLocation(), Site.Transform.Rotator());
        if (!Mill) return EGHResult::Blocked;
        Mill->SetMillFloor(Session, Site.FloorId, Intent.DefinitionId, MoveTemp(Site.Supports));
    }
    if (Change.Bag && !Change.Inventory->CommitSnapshot(MoveTemp(*Change.Bag), Intent.Inventory, Intent.Layout))
    {
        if (Mill) Mill->Destroy();
        return EGHResult::Stale;
    }

    // 所有可能拒绝的操作均已完成，同一笔变更只推进一次版本。
    ++J.Revision;
    if (Mill)
    {
        J.Mill = Mill;
        J.FacilityChanged = J.Revision;
    }
    if (Change.Wallet && Change.Wallet->Balance != J.Wallet.Balance)
    {
        J.Wallet = *Change.Wallet;
        J.WalletChanged = J.Revision;
    }
    if (Change.Quest)
    {
        J.Quest = MoveTemp(*Change.Quest);
        J.QuestChanged = J.Revision;
    }
    if (Change.Skills) J.Skills = MoveTemp(*Change.Skills);
    if (Change.Remaining) J.Camp->Take(Intent.Action == EGHAction::Harvest, *Change.Remaining);
    if (Change.bCollectLoot)
    {
        Session.Rewards.Collect(J.Loot);
        J.LootChanged = J.Revision;
    }
    return EGHResult::Success;
}
