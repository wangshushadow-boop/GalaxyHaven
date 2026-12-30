#include "Journey/GHJourneyHandlers.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    ERoute Route(EGHAction Action)
    {
        switch (Action)
        {
        case A::Open: return ERoute::Camp;
        case A::Hunt: return ERoute::Encounter;
        case A::Charge: case A::ReleaseCharge: case A::CancelCharge: return ERoute::Melee;
        case A::Guard: case A::MultiHit: return ERoute::Training;
        case A::Dash: return ERoute::Skill;
        case A::Mount: case A::Dismount: return ERoute::Mount;
        case A::StockCraft: return ERoute::StockCraft;
        case A::StartRecipe: case A::Collect: case A::BuildMill: return ERoute::Production;
        case A::CraftRecipe: return ERoute::Craft;
        case A::Wear: case A::Remove: return ERoute::Equipment;
        case A::Accept: case A::TurnIn: return ERoute::Quest;
        case A::Loot: return ERoute::Reward;
        case A::Learn: return ERoute::Learning;
        case A::Trade: return ERoute::Trade;
        default: return Resource::CampSlot(Action) != INDEX_NONE ? ERoute::Resource : ERoute::Invalid;
        }
    }

    R CampAction(const FContext& C, AGHFieldStation*& Opened)
    {
        if (C.Player.Ranged().DrawingBow() || !C.Player.Actions().Allows(EGHMotion::Interact)) return R::Blocked;
        Opened = AGHFieldStation::Nearby(C.Player);
        if (!Opened) return R::TooFar;
        return C.Journal.Camp == Opened || C.Journal.CanAdvance(A::Open) ? R::Success : R::Stale;
    }
}
