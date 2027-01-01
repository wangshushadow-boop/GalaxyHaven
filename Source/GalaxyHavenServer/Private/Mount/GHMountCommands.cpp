#include "Action/GHMotionCommands.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult GH::Mount::HandleRide(AGHPlanetCharacter& Player, EGHAction Action, const AGHFieldStation* Camp)
{
    using R = EGHResult;
    auto* Vehicle = Player.Mount();
    if (!Vehicle) return R::Blocked;
    if (Action == EGHAction::Dismount)
        return Player.Actions().Allows(EGHMotion::Dismount) && Vehicle->TryDismount() ? R::Success : R::Blocked;
    if (!IsValid(Camp)) return R::NotReady;
    if (!Camp->InReach(Player)) return R::TooFar;
    if (!Player.Actions().Allows(EGHMotion::Mount) || (Player.WinchTool() && Player.WinchTool()->State().A.Id) ||
        !Vehicle->TryMount()) return R::Blocked;
    return R::Success;
}
