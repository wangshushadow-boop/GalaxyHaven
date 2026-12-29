#include "Action/GHMotionCommands.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult GH::Mount::HandleRide(AGHPlanetCharacter& Player, EGHAction Action, const AGHFieldStation* Camp)
{
    using R = EGHResult;
    if (Action == EGHAction::Dismount)
        return Player.Actions().Allows(EGHMotion::Dismount) && Player.Mount().TryDismount() ? R::Success : R::Blocked;
    if (!IsValid(Camp)) return R::NotReady;
    if (!Camp->InReach(Player)) return R::TooFar;
    if (!Player.Actions().Allows(EGHMotion::Mount) || Player.WinchTool().State().A.Id ||
        !Player.Mount().TryMount()) return R::Blocked;
    return R::Success;
}
