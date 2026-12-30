#include "Abilities/GHSkillBook.h"
#include "Abilities/GHSkillCatalog.h"
#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"
#include <gametools/skill/eligibility.hpp>

EGHResult FGHSkillBook::CheckLearn(const FGHSkillDefinition* Skill, const FGHQuestLog& Quests) const
{
    if (!Skill || Skill->Id <= 0) return EGHResult::Invalid;
    using namespace gametools::skill;
    const auto Status = check_learn(Knows(Skill->Id), Quests.Unlocks(Skill->RequiredQuest), Skill->LearnPrice);
    if (Status == LearnStatus::MissingPrerequisites) return EGHResult::Blocked;
    if (Status == LearnStatus::AlreadyKnown) return EGHResult::Already;
    return Status == LearnStatus::Success ? EGHResult::Success : EGHResult::Invalid;
}
