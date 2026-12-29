#pragma once

#include "Journey/GHJourney.h"

class FGHJourneyService
{
public:
    static EGHResult Decide(UGHPlayerSession& Session, const FGHJourneyRequest& Intent);
};
