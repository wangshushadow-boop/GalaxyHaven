#pragma once

#include "Action/GHActorIntent.h"
#include "Journey/GHJourney.h"

namespace GH::Journey::Server { struct FContext; }

class FGHJourneyService
{
public:
    static TOptional<EGHResult> Submit(UGHJourney& Journey, const FGHJourneyRequest& Request);
#if WITH_DEV_AUTOMATION_TESTS
    static EGHResult Decide(UGHPlayerSession& Session, const FGHJourneyRequest& Request)
    {
        return Decide({Request.Motion, Session}, Request);
    }
#endif

private:
    static EGHResult Decide(const FGHActorAuthority& Authority, const FGHJourneyRequest& Request);
    static EGHResult DispatchWork(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
};
