#include "Action/GHJourneyCommands.h"
#include "Abilities/GHSkillCatalog.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult GH::Skills::HandleDash(const GH::Journey::Server::FContext& C)
{
    using R = EGHResult;
    if (C.Authority.Player() != &C.Player) return R::Stale;
    if (!C.Selection.Skill) return R::Invalid;
    auto Skill = *C.Selection.Skill;
    if (!C.Journal.Skills.Knows(Skill.Id)) return R::NotReady;
    Skill.Cost = Skill.StaminaCost(C.Journal.Quest);
    Skill.CooldownMs = Skill.Cooldown(C.Journal.Quest);
    bool bExhausted = false;
    if (C.Player.TryDash(C.Authority, MoveTemp(Skill), &bExhausted)) return R::Success;
    return bExhausted ? R::Exhausted : R::Cooldown;
}
