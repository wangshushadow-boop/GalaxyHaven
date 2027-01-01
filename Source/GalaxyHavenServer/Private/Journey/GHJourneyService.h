#pragma once

#include "Journey/GHJourney.h"

struct FWorkTicket;

class FGHJourneyService
{
public:
    static TOptional<EGHResult> Submit(UGHJourney& Journey, const FGHJourneyRequest& Request);
    static void FinishWork(UGHJourney& Journey, const FWorkTicket& Ticket, int32 Id, EGHResult Result);
    static EGHResult Decide(UGHPlayerSession& Session, const FGHJourneyRequest& Intent);
};
