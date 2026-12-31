#include "Action/GHMotionCommands.h"
#include "Abilities/GHSkillBook.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult GH::Skills::HandleDash(AGHPlanetCharacter& Player, int32 SkillId, const FGHSkillBook& Skills)
{
    using R = EGHResult;
    if (!Skills.Knows(SkillId)) return R::NotReady;
    bool bExhausted = false;
    if (Player.TryDash(SkillId, &bExhausted)) return R::Success;
    return bExhausted ? R::Exhausted : R::Cooldown;
}
