#pragma once

#include "Action/GHActorIntent.h"
#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"

// 领域命令共享同步上下文。异步工作只保留原授权与所需的业务快照。
namespace GH::Journey::Server
{
    struct FContext
    {
        AGHPlanetCharacter& Player;
        const AGHGalaxyGameState& State;
        const FGHJourneyRequest& Intent;
        const FGHJournal& Journal;
        FSelection Selection;
        const FGHActorAuthority& Authority;
    };
}

namespace GH::Combat
{
    EGHResult HandleHunt(const GH::Journey::Server::FContext& C);
    EGHResult HandleMelee(const GH::Journey::Server::FContext& C);
    EGHResult HandleTraining(const GH::Journey::Server::FContext& C);
}

namespace GH::Skills
{
    EGHResult HandleDash(const GH::Journey::Server::FContext& C);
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
