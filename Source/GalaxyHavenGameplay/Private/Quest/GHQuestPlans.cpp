#include "Quest/GHQuestPlans.h"
#include "Resource/GHHarvest.h"
#include <gametools/combat/contribution.hpp>
#include <gametools/quest/progress.hpp>

bool FGHFieldHuntRules::HasCredit(int32 HitLife, int32 CurrentLife, double LastHitTime, double At, double DistanceSqCm) const
{
    using namespace gametools::combat;
    return qualifies_for_credit({HitLife, CurrentLife, At, LastHitTime + CreditSeconds,
        DistanceSqCm, FMath::Square(CreditRangeCm), Deadline::Inclusive});
}

const FGHQuestProgress& FGHQuestLog::Get(int32 Id) const
{
    static const FGHQuestProgress Available;
    const auto* Entry = Entries.FindByPredicate([Id](const auto& Quest){ return Quest.Id == Id; });
    return Entry ? *Entry : Available;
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
        if (Quest.Stage == EGHQuest::Claimed) continue;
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
        return Current.Stage >= EGHQuest::Active && Current.Stage <= EGHQuest::Claimed ?
            EGHResult::Already : EGHResult::Invalid;
    }

    EGHResult AcceptQuest(FGHQuestLog& Log, const FGHQuestDefinition* Offer, int32 InventoryRevision)
    {
        using namespace quest;
        if (!Offer || Offer->Reward < 0) return EGHResult::Invalid;
        const bool bGather = Offer->NeedsInventory();
        if (bGather)
        {
            if (InventoryRevision <= 0 || Offer->MonsterId || !Resource::CanGather(Offer->Material)) return EGHResult::Invalid;
        }
        else if (!IsDefeatQuest(Offer->Kind) || Offer->MonsterId <= 0 || Offer->Material != Inventory::ResourceCount)
            return EGHResult::Invalid;
        if (const auto Result = CheckAcceptQuest(Log, Offer->Id); Result != EGHResult::Success) return Result;
        FGHQuestProgress Quest;
        if (!ApplyProgress(Quest, advance(Offer->Target, {}, {EventKind::Accept}))) return EGHResult::Invalid;
        Quest.Id = Offer->Id;
        Quest.Kind = Offer->Kind;
        Quest.Label = Offer->Label;
        Quest.MonsterId = Offer->MonsterId;
        Quest.Material = Offer->Material;
        Quest.LastGatherOperation = bGather ? InventoryRevision : 0;
        Quest.Target = Offer->Target;
        Quest.Reward = Offer->Reward;
        Log.Entries.Add(MoveTemp(Quest));
        return EGHResult::Success;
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

    EGHResult Claim(FGHQuestLog& Log, int32 Id, TFunctionRef<EGHResult(int32)> Credit)
    {
        using namespace quest;
        auto* Entry = Log.Entries.FindByPredicate([Id](const auto& Q){ return Q.Id == Id; });
        if (!Entry) return EGHResult::NotReady;
        auto& Quest = *Entry;
        if (Quest.Stage == EGHQuest::Claimed) return EGHResult::Already;
        if (Quest.Stage != EGHQuest::Ready) return EGHResult::NotReady;
        if (Quest.Id <= 0 || Quest.Reward < 0) return EGHResult::Invalid;
        const auto Plan = advance(Quest.Target, {Stage::Ready, Quest.Progress}, {EventKind::Claim});
        if (Plan.status != QuestStatus::Success || !Plan.claim_requested || Plan.next.stage != Stage::Claimed)
            return EGHResult::NotReady;
        const auto Result = Credit(Quest.Reward);
        if (Result == EGHResult::Success) Quest.Stage = EGHQuest::Claimed;
        return Result;
    }
}
