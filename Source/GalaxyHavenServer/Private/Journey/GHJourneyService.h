#pragma once
#include "Journey/GHJourney.h"

namespace GH::Journey::Server { struct FContext; struct FChange; }

class FGHJourneyService
{
public:
    static EGHResult Decide(UGHJourney& Session, const FGHJourneyRequest& Intent);

private:
    static EGHResult Commit(UGHJourney& Session, const GH::Journey::Server::FContext& Context,
        GH::Journey::Server::FChange& Change);
};
