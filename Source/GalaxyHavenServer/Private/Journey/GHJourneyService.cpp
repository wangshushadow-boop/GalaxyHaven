#include "Journey/GHJourneyService.h"
#include "Journey/GHJourneyHandlers.h"
#include "Journey/GHJourneyPlans.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

namespace
{
    // 旧接口也要匹配固定条目和当前目录。后续处理器只接收已核对的编号。
    EGHResult CheckDefinition(FGHJourneyRequest& Intent, const AGHGalaxyGameState& State)
    {
        using namespace GH::Journey;
        using A = EGHAction;
        if (Intent.Action == A::Accept)
        {
            const auto& Quests = State.GetQuestCatalog();
            if (Intent.DefinitionId <= 0) return EGHResult::Invalid;
            if (!Quests.Version || Intent.CatalogVersion != Quests.Version) return EGHResult::Stale;
            return Quests.Find(Intent.DefinitionId) ? EGHResult::Success : EGHResult::Invalid;
        }
        if (Intent.Action == A::Learn || Intent.Action == A::Dash)
        {
            const auto& Skills = State.GetSkillCatalog();
            if (Intent.DefinitionId <= 0) return EGHResult::Invalid;
            if (!Skills.Version || Intent.CatalogVersion != Skills.Version) return EGHResult::Stale;
            return Skills.Find(Intent.DefinitionId) ? EGHResult::Success : EGHResult::Invalid;
        }
        // 建厂的默认编号只在客户端快捷入口补齐，专服始终核对显式选中的设施。
        const bool bSelectable = Intent.Action == A::Trade || Intent.Action == A::StartRecipe ||
            Intent.Action == A::CraftRecipe || Intent.Action == A::BuildMill;
        const int32 Fixed = bSelectable ? 0 : DefaultId(Intent.Action);
        if (!Fixed && !bSelectable)
            return Intent.DefinitionId || Intent.CatalogVersion ? EGHResult::Invalid : EGHResult::Success;
        if (Fixed && !Intent.DefinitionId) Intent.DefinitionId = Fixed;
        if (Intent.DefinitionId <= 0 || (Fixed && Fixed != Intent.DefinitionId))
            return EGHResult::Invalid;
        const auto& Catalog = State.GetJourneyCatalog();
        if (!Catalog.Version || Intent.CatalogVersion != Catalog.Version) return EGHResult::Stale;
        return ResolveDefinition(Intent.Action, Intent.DefinitionId, State.GetWorld())
            ? EGHResult::Success : EGHResult::Invalid;
    }
}

EGHResult FGHJourneyService::Decide(UGHJourney& Session, const FGHJourneyRequest& Request)
{
    using namespace GH::Journey::Server;
    auto* PC = Cast<APlayerController>(Session.GetOwner());
    auto* Player = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    UWorld* World = Session.GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!Player || Player->GetController() != PC || !State || !State->GetHomeScene() ||
        !State->GetHomeScene()->IsReady() || !Player->HasAuthority() ||
        World->GetNetMode() != NM_DedicatedServer) return EGHResult::Invalid;

    const auto Kind = Route(Request.Action);
    if (Kind == ERoute::Invalid || (Kind != ERoute::StockCraft &&
        (Request.StockMaterial || Request.StockShape || Request.StockCount))) return EGHResult::Invalid;
    auto Intent = Request;
    // 近战在处理器内拒绝非法目录字段，确保匹配的松键仍会消费当次按压。
    if (Kind != ERoute::Melee)
    {
        const auto Entry = CheckDefinition(Intent, *State);
        if (Entry != EGHResult::Success) return Entry;
    }
    const FContext Context{*Player, *State, Intent, Session.Journal, Session.bAtMill};
    if (!IsTransaction(Kind))
    {
        AGHFieldStation* Opened = nullptr;
        const auto Result = Execute(Kind, Context, Opened);
        if (Result == EGHResult::Success && Opened && Session.Journal.Camp != Opened)
        {
            Session.Journal.Camp = Opened;
            ++Session.Journal.Revision;
            Session.Journal.FacilityChanged = Session.Journal.Revision;
        }
        return Result;
    }

    if (Intent.Action == EGHAction::Loot)
    {
        const auto& J = Session.Journal;
        if (Session.Drops.IsEmpty() || Session.Drops.Num() != J.PendingLoot) return EGHResult::NotReady;
        const auto& Head = Session.Drops[0];
        if (Head.TableId != J.LootTableId || Head.TableVersion != J.LootVersion ||
            Head.Material != J.LootMaterial || Head.Amount != J.LootAmount) return EGHResult::NotReady;
    }
    auto* Inventory = PC->FindComponentByClass<UGHInventoryComponent>();
    if (!Inventory) return EGHResult::Invalid;
    FChange Change;
    const auto Result = Plan(Kind, Context, Inventory->GetSnapshot(), Change);
    if (Result != EGHResult::Success) return Result;
    return Commit(Session, *Inventory, Context, Change);
}

EGHResult FGHJourneyService::Commit(UGHJourney& Session, UGHInventoryComponent& Inventory,
    const GH::Journey::Server::FContext& Context, GH::Journey::Server::FChange& Change)
{
    using A = EGHAction;
    const auto& Intent = Context.Intent;
    const auto Action = Intent.Action;
    auto& Next = Change.Next;
    auto& Player = Context.Player;
    auto* World = Player.GetWorld();
    const bool bStart = Action == A::Start || Action == A::StartRecipe;

    // 学习只修改日志和 GAS。成功授予后不再有可能失败的库存写入。
    if (Action == A::Learn && (Change.Bag.IsSet() || !Player.LearnDash(Intent.DefinitionId))) return EGHResult::Blocked;
    if (const auto* Floor = Change.Floor)
    {
        if (!Change.MillSupports.Contains(Floor->Id)) return EGHResult::NoFloor;
        auto* Mill = World->SpawnActor<AGHFieldStation>(Change.MillTransform.GetLocation(), Change.MillTransform.Rotator());
        if (!Mill) return EGHResult::Blocked;
        Mill->SetMillFloor(Floor->Id, Intent.DefinitionId, MoveTemp(Change.MillSupports));
        Mill->Operator = &Session;
        Next.Mill = Mill;
    }
    if (Change.Bag && !Inventory.CommitSnapshot(MoveTemp(*Change.Bag), Intent.Inventory, Intent.Layout))
    {
        if (Change.Floor)
        {
            Next.Mill->Operator = nullptr;
            Next.Mill->Destroy();
        }
        return EGHResult::Stale;
    }
    if (Action == A::Harvest || Action == A::Mine) Next.Camp->Take(Action == A::Harvest, Change.Remaining);
    if (Action == A::Loot)
    {
        Session.Drops.RemoveAt(0);
        Session.RefreshLoot(Next);
    }
    ++Next.Revision;
    if (Next.Balance != Session.Journal.Balance) Next.WalletChanged = Next.Revision;
    if (Next.Quest != Session.Journal.Quest) Next.QuestChanged = Next.Revision;
    if (Action == A::Loot) Next.LootChanged = Next.Revision;
    if (Change.Floor) Next.FacilityChanged = Next.Revision;
    Session.Journal = Next;
    if (bStart)
    {
        Session.bAtMill = Change.bAtMill;
        World->GetTimerManager().SetTimer(Session.OrderTimer, &Session, &UGHJourney::FinishOrder,
            Next.OrderDurationMs / 1000.f);
        Session.SetOperating(true);
    }
    if (Change.bAtMill && (bStart || Action == A::Collect))
    {
        Next.Mill->bMillInUse = bStart;
        Next.Mill->ForceNetUpdate();
    }

    // 仅首次提交播放手势。重放由请求层直接返回，不进入提交路径。
    auto& Hands = Player.Hands();
    switch (Action)
    {
    case A::Harvest:
    case A::Mine:
    {
        const bool bWood = Action == A::Harvest;
        const FVector Point = Next.Camp->GetActorTransform().TransformPosition(FVector(bWood ? -31. : 33., 0., 76.));
        Hands.ShowGesture(bWood ? EGHWorkGesture::Harvest : EGHWorkGesture::Mine, Point);
        break;
    }
    case A::Start:
    case A::StartRecipe:
    case A::Craft:
    case A::CraftRecipe:
    case A::StockCraft:
        Hands.ShowGesture(EGHWorkGesture::Operate);
        break;
    case A::BuildMill:
        Hands.ShowGesture(EGHWorkGesture::Place);
        break;
    case A::Collect:
        Hands.ShowGesture(EGHWorkGesture::Pickup);
        break;
    default: break;
    }
    return EGHResult::Success;
}
