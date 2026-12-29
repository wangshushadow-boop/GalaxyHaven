#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHProgressPlans.h"
#include "Economy/GHTradePlans.h"
#include "Production/GHProductionPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Players
{
    using A = EGHAction;
    using R = EGHResult;

    bool JournalMatches(FTransactionVersions Expected, const FGHJournal& Journal)
    {
        // 旧请求若只错过了工单完工等无关变化，仍可用当前钱包或任务状态裁决。
        int32 Required = 0;
        switch (Expected.Action)
        {
        // 拆厂时已完工单保留成品和阶段，仍须刷新后才能改在营地领取。
        case A::StartRecipe: case A::Collect: Required = Journal.FacilityChanged; break;
        case A::TurnIn: Required = FMath::Max(Journal.WalletChanged, Journal.QuestChanged); break;
        case A::Accept: Required = Journal.QuestChanged; break;
        case A::Loot: Required = Journal.LootChanged; break;
        case A::Learn: case A::Trade: Required = Journal.WalletChanged; break;
        default: return true;
        }
        return Expected.Journal >= Required && Expected.Journal <= Journal.Revision;
    }

    bool TransactionMatches(FTransactionVersions Expected, const FGHJournal& Journal, const FGHInventorySnapshot* Bag)
    {
        return Journal.CanAdvance(Expected.Action) && JournalMatches(Expected, Journal) &&
            (!Bag || (Expected.Inventory == Bag->Revision && Expected.Layout == Bag->Layout.Version));
    }

    EGHResult CheckTransaction(const GH::Journey::Server::FContext& C, const FGHInventorySnapshot* Current, bool bRequireReach)
    {
        const auto& Intent = C.Intent;
        const auto Action = Intent.Action;
        const auto* World = C.Player.GetWorld();
        const auto* Camp = C.Journal.Camp.Get();
        // 目录交易和建材加工均检查报价。领取工单只认开工快照。
        const bool bQuoted = Intent.DefinitionId || Action == A::StockCraft;
        if (!TransactionMatches({Action, Intent.Journal, Intent.Inventory, Intent.Layout}, C.Journal, Current) ||
            (bQuoted && Intent.PriceVersion != GH::Journey::QuoteVersion(Action, World, Intent.CatalogVersion))) return R::Stale;
        if (C.Player.Ranged().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        const auto Motion = Action == A::Wear || Action == A::Remove ? EGHMotion::Equip : EGHMotion::Interact;
        if (!C.Player.Actions().Allows(Motion)) return R::Blocked;
        if (bRequireReach && !Camp->InReach(C.Player)) return R::TooFar;
        return R::Success;
    }
}

EGHResult FGHPlayerTransactions::Execute(UGHPlayerSession& Session, GH::Journey::Server::ERoute Kind,
    const GH::Journey::Server::FContext& C)
{
    using namespace GH::Players;
    using GH::Journey::Server::ERoute;
    auto& J = Session.Journal;
    const auto& Intent = C.Intent;
    if (Kind == ERoute::Reward && !Session.Rewards.CanCollect(J.Loot)) return R::NotReady;

    // 交单和学习不读库存，其他人的生产完成或本人的格位变化不应使请求失效。
    const bool bBag = Kind != ERoute::Learning && Kind != ERoute::Quest;
    auto* Inventory = bBag ? Session.GetOwner()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (bBag && !Inventory) return R::Invalid;
    const auto Check = CheckTransaction(C, Inventory ? &Inventory->GetSnapshot() : nullptr, Kind != ERoute::Equipment);
    if (Check != R::Success) return Check;

    auto Wallet = J.Wallet;
    const auto CommitWallet = [&]
    {
        if (Wallet.Balance == J.Wallet.Balance) return;
        J.Wallet = Wallet;
        J.WalletChanged = J.Revision;
    };
    if (Kind == ERoute::Learning)
    {
        auto Skills = J.Skills;
        const auto Result = Learn(Skills, Wallet, C.Selection.Skill);
        if (Result != R::Success) return Result;
        // 角色授予是最后一个可拒绝步骤。只有授予成功才写入技能书并扣款。
        if (!C.Player.GrantSkill(Intent.DefinitionId)) return R::Blocked;
        ++J.Revision;
        J.Skills = MoveTemp(Skills);
        CommitWallet();
        return R::Success;
    }
    if (Kind == ERoute::Quest)
    {
        const auto Result = Intent.Action == A::Accept
            ? GH::Quests::AcceptQuest(J.Quest, C.Selection.Quest)
            : TurnIn(J.Quest, Wallet);
        if (Result != R::Success) return Result;
        J.QuestChanged = ++J.Revision;
        CommitWallet();
        return R::Success;
    }

    auto Bag = Inventory->GetSnapshot();
    auto& Camp = *J.Camp;
    const auto* World = C.Player.GetWorld();
    const bool bWood = Intent.Action == A::Harvest;
    int32 Remaining = 0;
    R Result;
    switch (Kind)
    {
    case ERoute::Resource:
        if (Intent.Resource != Camp.Revision || Camp.Revision == MAX_int32) return R::Stale;
        Result = GH::Journey::Harvest(bWood, bWood ? Camp.Wood : Camp.Metal, Bag, Remaining, World);
        break;
    case ERoute::Equipment:
        Result = Intent.Action == A::CraftRecipe ? GH::Production::Recipe(C.Selection.Line, Bag, World)
            : GH::Inventory::InventoryResult(Bag.PlanSurveyPack(Intent.Action == A::Wear));
        break;
    case ERoute::StockCraft:
        Result = GH::Inventory::InventoryResult(Bag.PlanStockCraft(Intent.Stock.Material, EGHShape(Intent.Stock.Shape), Intent.Stock.Count));
        break;
    case ERoute::Reward: Result = GH::Rewards::PlanLoot(J.Loot, Bag); break;
    case ERoute::Trade: Result = GH::Economy::Exchange(C.Selection.Line, Bag, Wallet.Balance, World); break;
    default: return R::Invalid;
    }
    if (Result != R::Success) return Result;

    // 最后校验库存版本，写入相关领域后才发布穿戴变化。失败不会出队、扣款或消耗资源。
    return Inventory->CommitSnapshot(MoveTemp(Bag), Intent.Inventory, Intent.Layout, [&]
    {
        ++J.Revision;
        if (Kind == ERoute::Trade) CommitWallet();
        if (Kind == ERoute::Resource) Camp.Take(bWood, Remaining);
        if (Kind == ERoute::Reward)
        {
            Session.Rewards.Collect(J.Loot);
            J.LootChanged = J.Revision;
        }
    }) ? R::Success : R::Stale;
}
