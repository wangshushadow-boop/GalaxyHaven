#pragma once

#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"

namespace GH::Journey::Server
{
    enum class ERoute : uint8
    {
        Invalid, Camp, Melee, Training, Skill, Mount,
        Resource, Production, Equipment, Quest, Reward, Learning, Trade, StockCraft
    };

    // 请求、日志与目录条目只在本次同步调用中借用。
    struct FContext
    {
        AGHPlanetCharacter& Player;
        const AGHGalaxyGameState& State;
        const FGHJourneyRequest& Intent;
        const FGHJournal& Journal;
        FSelection Selection;
    };

    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action);
    ERoute Route(EGHAction Action);
    EGHResult CampAction(const FContext& C, AGHFieldStation*& Opened);
}
