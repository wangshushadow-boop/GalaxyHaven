#include "Abilities/GHSkillBook.h"
#include "Abilities/GHSkillCatalog.h"
#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"
#include <gametools/skill/eligibility.hpp>

const FGHSkillDefinition* FGHSkillBook::SelectDash(const FGHSkillCatalog& Catalog, int32 Selected, bool bNext) const
{
    const auto Available = [this](const FGHSkillDefinition& Skill)
    {
        return Skill.Supports(EGHAction::Dash) && Knows(Skill.Id);
    };
    // 目录按编号升序发布。未选或下架时优先疾步，只有已学且仍启用的位移可参与轮换。
    auto* Current = Catalog.Find(Selected ? Selected : GH::Skills::DefaultDash);
    if (!Current || !Available(*Current)) Current = Catalog.Entries.FindByPredicate(Available);
    if (!Current) return Catalog.Find(GH::Skills::DefaultDash); // 新角色仍可获得未学习提示。
    if (!bNext) return Current;
    for (const auto& Skill : Catalog.Entries)
        if (Skill.Id > Current->Id && Available(Skill)) return &Skill;
    return Catalog.Entries.FindByPredicate(Available);
}

EGHResult FGHSkillBook::CheckLearn(const FGHSkillDefinition* Skill, const FGHQuestLog& Quests) const
{
    if (!Skill || Skill->Id <= 0) return EGHResult::Invalid;
    using namespace gametools::skill;
    const auto Status = check_learn(Knows(Skill->Id), Quests.Unlocks(Skill->RequiredQuest), Skill->LearnPrice);
    if (Status == LearnStatus::MissingPrerequisites) return EGHResult::Blocked;
    if (Status == LearnStatus::AlreadyKnown) return EGHResult::Already;
    return Status == LearnStatus::Success ? EGHResult::Success : EGHResult::Invalid;
}
