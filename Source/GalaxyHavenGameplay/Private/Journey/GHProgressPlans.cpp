#include "Journey/GHJourneyRules.h"
#include "Abilities/GHSkillCatalog.h"
#include "Journey/GHQuestCatalog.h"
#include <gametools/quest/progress.hpp>
#include <gametools/skill/eligibility.hpp>

namespace GH::Journey
{
    using namespace gametools;

    static TOptional<EGHQuest> QuestStage(const quest::QuestResult& Plan)
    {
        if (Plan.status != quest::QuestStatus::Success) return {};
        switch (Plan.next.stage)
        {
        case quest::Stage::Available: return EGHQuest::Available;
        case quest::Stage::Active: return EGHQuest::Active;
        case quest::Stage::Ready: return EGHQuest::Ready;
        case quest::Stage::Claimed: return EGHQuest::Claimed;
        }
        return {};
    }

    static bool IsDefeatQuest(EGHQuestKind Kind)
    {
        return Kind == EGHQuestKind::Defeat || Kind == EGHQuestKind::FieldHunt;
    }

    EGHResult CheckAcceptQuest(const FGHQuestProgress& Quest, int32 OfferId)
    {
        if (Quest.Claimed.Contains(OfferId)) return EGHResult::Already;
        if (Quest.Stage == EGHQuest::Active || Quest.Stage == EGHQuest::Ready)
            return Quest.Id == OfferId ? EGHResult::Already : EGHResult::Busy;
        if (Quest.Stage != EGHQuest::Available && Quest.Stage != EGHQuest::Claimed) return EGHResult::Invalid;
        return EGHResult::Success;
    }

    EGHResult AcceptQuest(FGHQuestProgress& Quest, const FGHQuestDefinition* Offer)
    {
        using namespace quest;
        if (!Offer || !IsDefeatQuest(Offer->Kind)) return EGHResult::Invalid;
        if (const auto Result = CheckAcceptQuest(Quest, Offer->Id); Result != EGHResult::Success) return Result;
        const auto Plan = advance(Offer->Target, {}, {EventKind::Accept});
        const auto Next = QuestStage(Plan);
        if (!Next) return EGHResult::Invalid;
        Quest.Id = Offer->Id;
        Quest.Kind = Offer->Kind;
        Quest.Label = Offer->Label;
        Quest.MonsterId = Offer->MonsterId;
        Quest.Target = Offer->Target;
        Quest.Reward = Offer->Reward;
        Quest.Progress = Plan.next.current;
        Quest.Stage = *Next;
        return EGHResult::Success;
    }

    bool CreditDefeat(FGHQuestProgress& Quest, EGHQuestKind Kind, int32 MonsterId)
    {
        using namespace quest;
        if (Quest.Stage != EGHQuest::Active || !IsDefeatQuest(Kind) ||
            Quest.Kind != Kind || Quest.MonsterId != MonsterId) return false;
        const auto Plan = advance(Quest.Target, {Stage::Active, Quest.Progress}, {EventKind::Progress, 1});
        const auto Next = QuestStage(Plan);
        if (!Next) return false;
        Quest.Progress = Plan.next.current;
        Quest.Stage = *Next;
        return true;
    }

    EGHResult TurnIn(FGHQuestProgress& Quest, FGHWallet& Wallet)
    {
        using namespace quest;
        if (Quest.Stage == EGHQuest::Claimed) return EGHResult::Already;
        if (Quest.Stage != EGHQuest::Ready) return EGHResult::NotReady;
        const auto Plan = advance(Quest.Target, {Stage::Ready, Quest.Progress}, {EventKind::Claim});
        const auto Next = QuestStage(Plan);
        if (!Next || !Plan.claim_requested) return EGHResult::NotReady;
        if (const auto Result = ApplyBalance(Wallet.Balance, Quest.Reward); Result != EGHResult::Success) return Result;
        Quest.Claimed.Add(Quest.Id);
        Quest.Stage = *Next;
        return EGHResult::Success;
    }

    EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet, const FGHSkillDefinition* Skill)
    {
        if (!Skill) return EGHResult::Invalid;
        const auto Status = skill::check_learn(Skills.Knows(Skill->Id), true, Skill->LearnPrice);
        if (Status == skill::LearnStatus::AlreadyKnown) return EGHResult::Already;
        if (Status != skill::LearnStatus::Success) return EGHResult::Invalid;
        if (const auto Result = ApplyBalance(Wallet.Balance, -Skill->LearnPrice); Result != EGHResult::Success) return Result;
        Skills.Learned.Add(Skill->Id);
        return EGHResult::Success;
    }
}
