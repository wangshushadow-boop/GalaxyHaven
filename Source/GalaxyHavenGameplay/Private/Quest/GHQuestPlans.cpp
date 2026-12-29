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

    EGHResult CheckAcceptQuest(const FGHQuestProgress& Quest, int32 OfferId)
    {
        if (OfferId <= 0) return EGHResult::Invalid;
        if (Quest.Claimed.Contains(OfferId)) return EGHResult::Already;
        if (Quest.Stage == EGHQuest::Active || Quest.Stage == EGHQuest::Ready)
            return Quest.Id == OfferId ? EGHResult::Already : EGHResult::Busy;
        if (Quest.Stage != EGHQuest::Available && Quest.Stage != EGHQuest::Claimed) return EGHResult::Invalid;
        return EGHResult::Success;
    }

    EGHResult AcceptQuest(FGHQuestProgress& Quest, const FGHQuestDefinition* Offer, int32 InventoryRevision)
    {
        using namespace quest;
        if (!Offer || Offer->Reward < 0) return EGHResult::Invalid;
        const bool bGather = Offer->Kind == EGHQuestKind::Gather;
        if (bGather)
        {
            if (InventoryRevision <= 0 || Offer->MonsterId || !Resource::CanGather(Offer->Material)) return EGHResult::Invalid;
        }
        else if (!IsDefeatQuest(Offer->Kind) || Offer->MonsterId <= 0 || Offer->Material != Inventory::ResourceCount)
            return EGHResult::Invalid;
        if (const auto Result = CheckAcceptQuest(Quest, Offer->Id); Result != EGHResult::Success) return Result;
        if (!ApplyProgress(Quest, advance(Offer->Target, {}, {EventKind::Accept}))) return EGHResult::Invalid;
        Quest.Id = Offer->Id;
        Quest.Kind = Offer->Kind;
        Quest.Label = Offer->Label;
        Quest.MonsterId = Offer->MonsterId;
        Quest.Material = Offer->Material;
        Quest.LastGatherOperation = bGather ? InventoryRevision : 0;
        Quest.Target = Offer->Target;
        Quest.Reward = Offer->Reward;
        return EGHResult::Success;
    }

    bool CreditDefeat(FGHQuestProgress& Quest, EGHQuestKind Kind, int32 MonsterId)
    {
        using namespace quest;
        if (!IsDefeatQuest(Kind) || !Quest.TracksDefeat(Kind, MonsterId)) return false;
        return ApplyProgress(Quest, advance(Quest.Target, {Stage::Active, Quest.Progress}, {EventKind::Progress, 1}));
    }

    bool CreditGather(FGHQuestProgress& Quest, const Inventory::FAmounts& Amounts, int32 Operation)
    {
        if (Quest.Kind != EGHQuestKind::Gather || Quest.Stage != EGHQuest::Active || Quest.Id <= 0 ||
            Quest.Material >= Amounts.size() || Quest.LastGatherOperation <= 0 || Operation <= 0) return false;
        const auto Plan = quest::credit_once(Quest.Target, {quest::Stage::Active, Quest.Progress},
            Quest.LastGatherOperation, Operation, Amounts[Quest.Material]);
        if (!ApplyProgress(Quest, Plan)) return false;
        Quest.LastGatherOperation = Operation;
        return true;
    }

    EGHResult CheckClaim(const FGHQuestProgress& Quest)
    {
        using namespace quest;
        if (Quest.Stage == EGHQuest::Claimed || Quest.Claimed.Contains(Quest.Id)) return EGHResult::Already;
        if (Quest.Stage != EGHQuest::Ready) return EGHResult::NotReady;
        if (Quest.Id <= 0 || Quest.Reward < 0) return EGHResult::Invalid;
        const auto Plan = advance(Quest.Target, {Stage::Ready, Quest.Progress}, {EventKind::Claim});
        return Plan.status == QuestStatus::Success && Plan.claim_requested && Plan.next.stage == Stage::Claimed
            ? EGHResult::Success : EGHResult::NotReady;
    }
}
