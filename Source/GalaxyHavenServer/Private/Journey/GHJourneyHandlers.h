#pragma once

#include "Action/GHJourneyCommands.h"

namespace GH::Journey::Server
{
    enum class ERoute : uint8
    {
        Invalid, Camp, Encounter, Melee, Training, Skill, Mount,
        Resource, Production, Equipment, Quest, Reward, Learning, Trade, StockCraft, Craft
    };

    ERoute Route(EGHAction Action);
    EGHResult CampAction(const FContext& C, AGHFieldStation*& Opened);
}
