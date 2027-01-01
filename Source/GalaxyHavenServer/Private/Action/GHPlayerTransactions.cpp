#include "Action/GHPlayerTransactions.h"
#include "Data/GHOfferCatalog.h"
#include "Resource/GHHarvest.h"
#include "Inventory/GHInventoryComponent.h"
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
        case A::StartRecipe: case A::Collect:
            Required = Journal.FacilityChanged;
            // 制造委托还会改变新单工时和领取进度。无此路线时保留原有的并行生产。
            if (Expected.Journal < Journal.QuestChanged && Journal.Quest.Entries.ContainsByPredicate(
                [](const auto& Q){ return Q.Kind == EGHQuestKind::Craft; })) return false;
            break;
        case A::TurnIn: case A::Learn: Required = FMath::Max(Journal.WalletChanged, Journal.QuestChanged); break;
        case A::Accept: case A::CraftRecipe: Required = Journal.QuestChanged; break;
        case A::Loot: Required = Journal.LootChanged; break;
        case A::Trade: Required = Journal.WalletChanged; break;
        default: return true;
        }
        return Expected.Journal >= Required && Expected.Journal <= Journal.Revision;
    }

    bool TransactionMatches(FTransactionVersions Expected, const FGHJournal& Journal, const FGHInventorySnapshot* Bag)
    {
        // 采集只在实得材料匹配委托时写日志，由采集试算复核该次写入。
        return (Resource::CampSlot(Expected.Action) != INDEX_NONE || Journal.CanAdvance(Expected.Action)) && JournalMatches(Expected, Journal) &&
            (!Bag || (Expected.Inventory == Bag->Revision && Expected.Layout == Bag->Layout.Version));
    }

    EGHResult CheckTransaction(const GH::Journey::Server::FContext& C, const FGHInventorySnapshot* Current, bool bRequireReach)
    {
        if (C.Authority.Player() != &C.Player) return R::Stale;
        const auto& Intent = C.Intent;
        const auto Action = Intent.Action;
        const auto* World = C.Player.GetWorld();
        // 目录交易和建材加工均检查报价。领取工单只认开工快照。
        const bool bQuoted = Intent.DefinitionId || Action == A::StockCraft;
        if (!TransactionMatches({Action, Intent.Journal, Intent.Inventory, Intent.Layout}, C.Journal, Current) ||
            (bQuoted && Intent.PriceVersion != GH::Offers::QuoteVersion(Action, World, Intent.CatalogVersion))) return R::Stale;
        if (Action == A::Wear || Action == A::Remove)
            return C.Player.Hands().CanChangeWearables() ? R::Success : R::Blocked;
        if (!C.Player.Actions().Allows(EGHMotion::Interact)) return R::Blocked;
        const auto* Camp = C.Journal.Camp.Get();
        if (!IsValid(Camp)) return R::NotReady;
        if (bRequireReach)
        {
            const auto Revision = C.Journal.Revision;
            if (!Camp->InReach(C.Player)) return R::TooFar;
            if (C.Authority.Player() != &C.Player || C.Journal.Revision != Revision || C.Journal.Camp != Camp ||
                !IsValid(Camp)) return R::Stale;
        }
        return R::Success;
    }
    EGHResult WithInventory(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C, bool bRequireReach,
        TFunctionRef<EGHResult(FGHInventorySnapshot&)> Plan, TFunctionRef<void()> Commit)
    {
        if (C.Authority.BoundSession() != &Session || &Session.State() != &C.Journal) return R::Invalid;
        auto* Inventory = UGHInventoryComponent::ForPlayer(C.Player);
        if (!Inventory) return R::Invalid;
        const auto Status = CheckTransaction(C, &Inventory->GetSnapshot(), bRequireReach);
        if (Status != R::Success) return Status;
        const int32 Revision = C.Journal.Revision;
        auto Bag = Inventory->GetSnapshot();
        const auto Result = Plan(Bag);
        if (Result != R::Success) return Result;
        // 试算和库存预留都可能同步回调。写入前只接受同一授权和同一份日志。
        const auto Current = [&]
        {
            return C.Authority.Player() == &C.Player && C.Journal.Revision == Revision &&
                UGHInventoryComponent::ForPlayer(C.Player) == Inventory;
        };
        if (!Current()) return R::Stale;
        using GH::Inventory::EGrant;
        return Inventory->CommitSnapshot(MoveTemp(Bag), C.Intent.Inventory, C.Intent.Layout, Commit,
            Resource::CampSlot(C.Intent.Action) != INDEX_NONE ? EGrant::Gather : EGrant::Materials, nullptr, Current);
    }
}
