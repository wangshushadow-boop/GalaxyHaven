#pragma once

#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"

namespace GH::Journey::Server
{
    enum class ERoute : uint8
    {
        Invalid, Camp, Encounter, Melee, Training, Skill, Mount,
        Resource, Production, Equipment, Quest, Reward, Learning, Trade, StockCraft, Craft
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

    ERoute Route(EGHAction Action);
    EGHResult CampAction(const FContext& C, AGHFieldStation*& Opened);
}

namespace GH::Combat
{
    EGHResult HandleHunt(const GH::Journey::Server::FContext& C);
}

namespace GH::Skills
{
    EGHResult Purchase(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}

namespace GH::Quests
{
    EGHResult HandleQuest(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}

namespace GH::Economy
{
    EGHResult Trade(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}

namespace GH::Rewards
{
    EGHResult Collect(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}

namespace GH::Resource
{
    EGHResult Gather(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}

namespace GH::Inventory
{
    EGHResult Equip(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}

namespace GH::Production
{
    EGHResult CraftRecipe(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
    EGHResult CraftStock(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
}
