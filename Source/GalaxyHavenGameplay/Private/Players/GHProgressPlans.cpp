#include "Players/GHProgressPlans.h"
#include "Abilities/GHSkillCatalog.h"
#include "Economy/GHTradePlans.h"
#include "Quest/GHQuestPlans.h"

namespace GH::Players
{
    EGHResult TurnIn(FGHQuestProgress& Quest, FGHWallet& Wallet)
    {
        if (const auto Check = Quests::CheckClaim(Quest); Check != EGHResult::Success) return Check;
        const auto Credit = Economy::ApplyBalance(Wallet.Balance, Quest.Reward);
        if (Credit == EGHResult::Success) Quest.RecordClaim();
        return Credit;
    }

    EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet, const FGHSkillDefinition* Skill)
    {
        if (const auto Check = Skills.CheckLearn(Skill); Check != EGHResult::Success) return Check;
        const auto Debit = Economy::ApplyBalance(Wallet.Balance, -int64(Skill->LearnPrice));
        if (Debit == EGHResult::Success) Skills.RecordLearning(Skill->Id);
        return Debit;
    }
}
