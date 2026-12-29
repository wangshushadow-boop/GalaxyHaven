#include "Abilities/GHSkillBook.h"
#include "Abilities/GHSkillCatalog.h"
#include "Shared/GHResult.h"
#include <gametools/skill/eligibility.hpp>

EGHResult FGHSkillBook::CheckLearn(const FGHSkillDefinition* Skill) const
{
    if (!Skill || Skill->Id <= 0) return EGHResult::Invalid;
    using namespace gametools::skill;
    const auto Status = check_learn(Knows(Skill->Id), true, Skill->LearnPrice);
    if (Status == LearnStatus::AlreadyKnown) return EGHResult::Already;
    return Status == LearnStatus::Success ? EGHResult::Success : EGHResult::Invalid;
}
