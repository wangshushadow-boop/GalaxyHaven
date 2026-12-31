#include "Quest/GHQuestPlans.h"
#include "Resource/GHHarvest.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHPlayerSession.h"
#include <gametools/combat/contribution.hpp>
#include <gametools/quest/progress.hpp>

bool FGHFieldHuntRules::HasCredit(int32 HitLife, int32 CurrentLife, double LastHitTime, double At, double DistanceSqCm) const
{
    using namespace gametools::combat;
    return qualifies_for_credit({HitLife, CurrentLife, At, LastHitTime + CreditSeconds,
        DistanceSqCm, FMath::Square(CreditRangeCm), Deadline::Inclusive});
}

bool FGHQuestProgress::ReturnDue() const
{
    return FreightQuantity() && !GetDefault<UGHPlanetCatalog>()->IsFreightStop(Destination);
}

bool FGHQuestProgress::CanDeliverAt(const FString& PlanetId) const
{
    return Kind != EGHQuestKind::Freight ||
        PlanetId.Equals(ReturnDue() ? GetDefault<UGHPlanetCatalog>()->DefaultId : Destination, ESearchCase::CaseSensitive);
}

// 存档依赖已锁定的条款。下架或改价不改变旧单，已关闭的终点可在主星退货。
bool FGHQuestLog::Valid(int32 InventoryRevision) const
{
    TSet<int32> Seen;
    for (const auto& Q : Entries)
    {
        if (Q.Id <= 0 || Seen.Contains(Q.Id) || Q.Target <= 0 || Q.Reward < 0 || Q.Progress < 0 ||
            Q.Stage < EGHQuest::Active || Q.Stage > EGHQuest::Returned ||
            (Q.Stage == EGHQuest::Active ? Q.Progress >= Q.Target : Q.Progress != Q.Target)) return false;
        Seen.Add(Q.Id);
        if (Q.Kind == EGHQuestKind::Freight)
        {
            if (Q.Stage == EGHQuest::Active || !Q.Reward || Q.Origin.IsEmpty() ||
                Q.Destination.IsEmpty() || Q.Origin == Q.Destination) return false;
        }
        else if (Q.Stage == EGHQuest::Returned || !Q.Origin.IsEmpty() || !Q.Destination.IsEmpty()) return false;
        if (Q.Kind == EGHQuestKind::Gather)
        {
            if (Q.LastGatherOperation <= 0 || Q.LastGatherOperation > InventoryRevision) return false;
        }
        else if (Q.LastGatherOperation) return false;
        if (Q.Kind == EGHQuestKind::Defeat || Q.Kind == EGHQuestKind::FieldHunt)
        {
            if (Q.MonsterId <= 0 || Q.Material != GH::Inventory::ResourceCount) return false;
        }
        else if ((Q.Kind != EGHQuestKind::Gather && Q.Kind != EGHQuestKind::Craft && Q.Kind != EGHQuestKind::Freight) ||
            Q.MonsterId || Q.Material >= GH::Inventory::MaterialCount()) return false;
    }
    return true;
}

const FGHQuestProgress& FGHQuestLog::Get(int32 Id) const
{
    static const FGHQuestProgress Available;
    const auto* Entry = Entries.FindByPredicate([Id](const auto& Quest){ return Quest.Id == Id; });
    return Entry ? *Entry : Available;
}

// 每份已交委托计一点熟练度。换星与读档直接使用领取记录，不另行维护经验账本。
int32 FGHQuestLog::Proficiency(EGHQuestKind Route) const
{
    int32 Level = 0;
    for (const auto& Quest : Entries)
        if (Quest.Stage == EGHQuest::Claimed && (Quest.Kind == Route ||
            (Route == EGHQuestKind::Defeat && Quest.Kind == EGHQuestKind::FieldHunt))) ++Level;
    return Level;
}

int32 FGHQuestLog::ReducedByProficiency(EGHQuestKind Route, int32 Base) const
{
    // 前两级各节省 10%，不足一单位的节省量舍去。只读已交单记录，不维护第二份等级。
    return Base - int32(int64(Base) * FMath::Min(2, Proficiency(Route)) / 10);
}

const FGHQuestProgress* FGHQuestLog::CampHunt(int32 Id) const
{
    return Entries.FindByPredicate([Id](const auto& Quest){ return (!Id || Id == Quest.Id) && Quest.CampHunt(); });
}

bool FGHQuestLog::CanSummon() const
{
    return CampHunt() || !Entries.ContainsByPredicate([](const auto& Quest)
    {
        return Quest.Stage == EGHQuest::Active && Quest.Kind == EGHQuestKind::FieldHunt;
    });
}

int32 FGHQuestLog::MatchingDefeat(EGHQuestKind Kind, int32 MonsterId, int32 Accepted) const
{
    if (Accepted > Entries.Num()) return 0;
    for (int32 Index = 0; Index < Accepted; ++Index)
        if (Entries[Index].TracksDefeat(Kind, MonsterId)) return Entries[Index].Id;
    return 0;
}

GH::Inventory::FAmounts FGHQuestLog::GatherNeeds() const
{
    GH::Inventory::FAmounts Needs{};
    // 一笔采集同时推进所有匹配任务。同材料取最大剩余量，不重复占用库存。
    for (const auto& Quest : Entries)
        if (Quest.Material < Needs.size())
            Needs[Quest.Material] = FMath::Max(Needs[Quest.Material], Quest.RemainingGather());
    return Needs;
}

int64 FGHQuestLog::ReservedRevisions() const
{
    int64 Pending = 0;
    for (const auto& Quest : Entries)
    {
        if (Quest.Settled()) continue;
        ++Pending; // 每份委托独立交单。
        if (Quest.Stage == EGHQuest::Active && Quest.Kind != EGHQuestKind::Gather)
            Pending += Quest.Target - Quest.Progress;
    }
    for (int32 Count : GatherNeeds()) Pending += Count;
    return Pending;
}

namespace GH::Quests
{
    using namespace gametools;

    static bool ApplyProgress(FGHQuestProgress& Quest, const quest::QuestResult& Plan)
    {
        if (Plan.status != quest::QuestStatus::Success) return false;
        switch (Plan.next.stage)
        {
        case quest::Stage::Active: Quest.Stage = EGHQuest::Active; break;
        case quest::Stage::Ready: Quest.Stage = EGHQuest::Ready; break;
        default: return false;
        }
        Quest.Progress = Plan.next.current;
        return true;
    }

    static bool IsDefeatQuest(EGHQuestKind Kind)
    {
        return Kind == EGHQuestKind::Defeat || Kind == EGHQuestKind::FieldHunt;
    }

    EGHResult CheckAcceptQuest(const FGHQuestLog& Log, int32 OfferId)
    {
        if (OfferId <= 0) return EGHResult::Invalid;
        const auto& Current = Log.Get(OfferId);
        if (!Current.Id) return EGHResult::Success;
        return Current.Stage >= EGHQuest::Active && Current.Stage <= EGHQuest::Returned ?
            EGHResult::Already : EGHResult::Invalid;
    }

    static EGHResult Start(const FGHQuestLog& Log, const FGHQuestDefinition& Offer, FGHQuestProgress& Next)
    {
        using namespace quest;
        if (const auto Result = CheckAcceptQuest(Log, Offer.Id); Result != EGHResult::Success) return Result;
        if (!Log.Unlocks(Offer.Prerequisite)) return EGHResult::NotReady;
        if (Offer.Reward < 0 || !ApplyProgress(Next, advance(Offer.Target, {}, {EventKind::Accept}))) return EGHResult::Invalid;
        static_cast<FGHQuestTerms&>(Next) = Offer;
        return EGHResult::Success;
    }

    EGHResult AcceptQuest(FGHQuestLog& Log, const FGHQuestDefinition* Offer, int32 InventoryRevision)
    {
        if (!Offer) return EGHResult::Invalid;
        FGHQuestProgress Quest;
        if (Offer->Kind == EGHQuestKind::Gather)
        {
            if (InventoryRevision <= 0 || Offer->MonsterId || !Resource::CanGather(Offer->Material)) return EGHResult::Invalid;
            Quest.LastGatherOperation = InventoryRevision;
        }
        else if (Offer->Kind == EGHQuestKind::Craft)
        {
            if (Offer->MonsterId || Offer->Material >= Inventory::MaterialCount()) return EGHResult::Invalid;
        }
        else if (!IsDefeatQuest(Offer->Kind) || Offer->MonsterId <= 0 || Offer->Material != Inventory::ResourceCount)
            return EGHResult::Invalid; // 货运必须连同背包一起试算。
        if (const auto Result = Start(Log, *Offer, Quest); Result != EGHResult::Success) return Result;
        Log.Entries.Add(MoveTemp(Quest));
        return EGHResult::Success;
    }

    EGHResult LoadFreight(const FGHJournal& Journal, const FGHQuestDefinition& Offer, const FString& PlanetId,
        FGHInventorySnapshot& Bag, FGHQuestLog& Out)
    {
        using namespace quest;
        using R = EGHResult;
        const auto* Sites = GetDefault<UGHPlanetCatalog>();
        if (Offer.Kind != EGHQuestKind::Freight || Offer.MonsterId || Offer.Material >= Inventory::MaterialCount() ||
            !Offer.Reward || Offer.Origin == Offer.Destination ||
            !Sites->IsFreightStop(Offer.Origin) || !Sites->IsFreightStop(Offer.Destination))
            return R::Invalid;
        if (!PlanetId.Equals(Offer.Origin, ESearchCase::CaseSensitive)) return R::Blocked;
        FGHQuestProgress Cargo;
        if (const auto Result = Start(Journal.Quest, Offer, Cargo); Result != R::Success) return Result;
        // 已装货的运单只待送达，唯一货权在这份快照。中转不再操作库存。
        if (!ApplyProgress(Cargo, advance(Offer.Target, {Stage::Active, 0}, {EventKind::Progress, Offer.Target})))
            return R::Invalid;
        auto Next = Journal.Quest;
        Next.Entries.Add(MoveTemp(Cargo));
        if (!Journal.CanAdvance(EGHAction::Accept, &Next)) return R::JournalLimit;
        Inventory::FAmounts Delta{};
        Delta[Offer.Material] = -Offer.Target;
        const auto Change = Bag.PlanMaterials(Delta);
        if (Change != Inventory::EChange::Success) return Inventory::InventoryResult(Change);
        Out = MoveTemp(Next);
        return R::Success;
    }

    EGHResult ReturnFreight(FGHQuestLog& Log, int32 Id, const FString& PlanetId, FGHInventorySnapshot& Bag)
    {
        auto* Cargo = Log.Entries.FindByPredicate([Id](const auto& Q){ return Q.Id == Id; });
        if (!Cargo || Cargo->Kind != EGHQuestKind::Freight || Cargo->Material >= Inventory::MaterialCount() ||
            Cargo->Target <= 0 || Cargo->Progress != Cargo->Target) return EGHResult::Invalid;
        if (Cargo->Settled()) return EGHResult::Already;
        if (!Cargo->ReturnDue() || !Cargo->CanDeliverAt(PlanetId)) return EGHResult::Blocked;
        Inventory::FAmounts Delta{};
        Delta[Cargo->Material] = Cargo->Target;
        const auto Change = Bag.PlanMaterials(Delta);
        if (Change == Inventory::EChange::Success) Cargo->Stage = EGHQuest::Returned;
        return Inventory::InventoryResult(Change);
    }

    bool CreditCraft(FGHQuestLog& Log, uint8 Material, int32 Quantity)
    {
        using namespace quest;
        if (Material >= Inventory::MaterialCount() || Quantity <= 0) return false;
        bool bChanged = false;
        for (auto& Quest : Log.Entries)
            if (Quest.Kind == EGHQuestKind::Craft && Quest.Stage == EGHQuest::Active && Quest.Material == Material)
                bChanged |= ApplyProgress(Quest, advance(Quest.Target, {Stage::Active, Quest.Progress},
                    {EventKind::Progress, Quantity}));
        return bChanged;
    }

    bool CreditDefeat(FGHQuestLog& Log, EGHQuestKind Kind, int32 MonsterId, int32 Accepted)
    {
        using namespace quest;
        if (Accepted == INDEX_NONE) Accepted = Log.Entries.Num();
        if (!IsDefeatQuest(Kind) || Accepted > Log.Entries.Num()) return false;
        bool bChanged = false;
        for (int32 Index = 0; Index < Accepted; ++Index)
        {
            auto& Quest = Log.Entries[Index];
            if (Quest.TracksDefeat(Kind, MonsterId))
                bChanged |= ApplyProgress(Quest, advance(Quest.Target, {Stage::Active, Quest.Progress}, {EventKind::Progress, 1}));
        }
        return bChanged;
    }

    bool CreditGather(FGHQuestLog& Log, const Inventory::FAmounts& Amounts, int32 Operation, EGHPlanetRole Site)
    {
        if (Operation <= 0) return false;
        bool bChanged = false;
        for (auto& Quest : Log.Entries)
        {
            if (Quest.Id == FirstVoyage && Site != EGHPlanetRole::Resource) continue;
            if (Quest.Id <= 0 || !Quest.RemainingGather() || Quest.Material >= Amounts.size() ||
                Quest.LastGatherOperation <= 0 || Amounts[Quest.Material] <= 0) continue;
            const auto Plan = quest::credit_once(Quest.Target, {quest::Stage::Active, Quest.Progress},
                Quest.LastGatherOperation, Operation, Amounts[Quest.Material]);
            if (!ApplyProgress(Quest, Plan)) continue;
            Quest.LastGatherOperation = Operation;
            bChanged = true;
        }
        return bChanged;
    }

    EGHResult Claim(FGHQuestLog& Log, int32 Id, const FString& PlanetId, TFunctionRef<EGHResult(int32)> Credit)
    {
        using namespace quest;
        auto* Entry = Log.Entries.FindByPredicate([Id](const auto& Q){ return Q.Id == Id; });
        if (!Entry) return EGHResult::NotReady;
        auto& Quest = *Entry;
        if (Quest.Settled()) return EGHResult::Already;
        if (Quest.Stage != EGHQuest::Ready) return EGHResult::NotReady;
        if (Quest.Id <= 0 || Quest.Reward < 0) return EGHResult::Invalid;
        if (Quest.ReturnDue() || !Quest.CanDeliverAt(PlanetId)) return EGHResult::Blocked;
        const auto Plan = advance(Quest.Target, {Stage::Ready, Quest.Progress}, {EventKind::Claim});
        if (Plan.status != QuestStatus::Success || !Plan.claim_requested || Plan.next.stage != Stage::Claimed)
            return EGHResult::NotReady;
        const auto Result = Credit(Quest.Reward);
        if (Result == EGHResult::Success) Quest.Stage = EGHQuest::Claimed;
        return Result;
    }
}
