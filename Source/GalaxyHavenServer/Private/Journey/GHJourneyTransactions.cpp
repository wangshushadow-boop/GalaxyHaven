#include "Journey/GHJourneyHandlers.h"
#include "GameFramework/Controller.h"
#include "Journey/GHJourneyPlans.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    using namespace GH::Inventory;
    using A = EGHAction;
    using R = EGHResult;

    static R PlanResource(const FContext& C, FChange& Change)
    {
        const auto& Camp = *C.Journal.Camp;
        if (C.Intent.Resource != Camp.Revision || Camp.Revision == MAX_int32) return R::Stale;
        const bool bWood = C.Intent.Action == A::Harvest;
        return Harvest(bWood, bWood ? Camp.Wood : Camp.Metal, Change.Bag.GetValue(), Change.Remaining.Emplace(0), C.Player.GetWorld());
    }

    static R PlanEquipment(const FContext& C, FGHInventorySnapshot& Bag)
    {
        const auto Action = C.Intent.Action;
        if (Action == A::CraftRecipe) return Recipe(C.Selection.Line, Bag, C.Player.GetWorld());
        return InventoryResult(Bag.PlanSurveyPack(Action == A::Wear));
    }

    static R PlanProgress(const FContext& C, FChange& Change)
    {
        const auto& J = C.Journal;
        if (C.Intent.Action == A::Accept) return AcceptQuest(Change.Quest.Emplace(J.Quest), C.Selection.Quest);
        if (C.Intent.Action == A::TurnIn)
            return TurnIn(Change.Quest.Emplace(J.Quest), Change.Wallet.Emplace(J.Wallet));

        const auto& Loot = J.Loot;
        if (C.Intent.Action != A::Loot || Loot.Pending <= 0 || Loot.Amount <= 0 ||
            Loot.Material < 0 || Loot.Material >= ResourceCount) return R::NotReady;
        FAmounts Delta{};
        Delta[Loot.Material] = Loot.Amount;
        Change.bCollectLoot = true;
        return InventoryResult(Change.Bag->PlanMaterials(Delta));
    }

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

    EGHResult Plan(ERoute Kind, const FContext& C, FChange& Change)
    {
        const auto& Intent = C.Intent;
        const auto Action = Intent.Action;
        const auto* World = C.Player.GetWorld();
        const auto* Camp = C.Journal.Camp.Get();
        // 只比较决策实际使用的快照。工单有独立编号和阶段，采集校验资源点，穿脱只核对格位和库存。
        const FGHInventorySnapshot* Current = nullptr;
        if (Kind != ERoute::Learning && Action != A::Accept && Action != A::TurnIn)
        {
            Change.Inventory = C.Player.GetController()->FindComponentByClass<UGHInventoryComponent>();
            if (!Change.Inventory) return R::Invalid;
            Current = &Change.Inventory->GetSnapshot();
        }
        // 目录交易和建材加工均检查报价。领取工单只认开工快照。
        const bool bQuoted = Intent.DefinitionId || Kind == ERoute::StockCraft;
        if (!TransactionMatches({Action, Intent.Journal, Intent.Inventory, Intent.Layout}, C.Journal, Current) ||
            (bQuoted && Intent.PriceVersion != QuoteVersion(Action, World, Intent.CatalogVersion))) return R::Stale;
        if (C.Player.Ranged().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        const auto Motion = Action == A::Wear || Action == A::Remove ? EGHMotion::Equip : EGHMotion::Interact;
        if (!C.Player.Actions().Allows(Motion)) return R::Blocked;
        if (Kind != ERoute::Production && Kind != ERoute::Equipment && !Camp->InReach(C.Player)) return R::TooFar;

        if (Current) Change.Bag.Emplace(*Current);
        switch (Kind)
        {
        case ERoute::StockCraft:
            return InventoryResult(Change.Bag->PlanStockCraft(Intent.Stock.Material, EGHShape(Intent.Stock.Shape), Intent.Stock.Count));
        case ERoute::Resource: return PlanResource(C, Change);
        case ERoute::Production: return PlanProduction(C, Change);
        case ERoute::Equipment: return PlanEquipment(C, Change.Bag.GetValue());
        case ERoute::Progress: return PlanProgress(C, Change);
        case ERoute::Learning:
            return Learn(Change.Skills.Emplace(C.Journal.Skills), Change.Wallet.Emplace(C.Journal.Wallet), C.Selection.Skill);
        case ERoute::Trade:
            return Exchange(C.Selection.Line, *Change.Bag, Change.Wallet.Emplace(C.Journal.Wallet).Balance, World);
        default: return R::Invalid;
        }
    }
}
