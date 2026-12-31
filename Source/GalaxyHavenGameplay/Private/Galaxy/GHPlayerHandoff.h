#pragma once

#include "Galaxy/GHTransit.h"

class AGHInventoryPlayerController;
struct FGHPlayerSlot;

struct FGHPlayerHandoff
{
    AGHInventoryPlayerController& PC;
    int32 SlotId = INDEX_NONE;
    FGuid FlightId{};
    TOptional<FGHFlightPlan> FlightPlan{};

    FText Join(const FString& Ticket);
    bool CommitLanding();
    bool Leave();
    void Transfer(const FString& Planet, int32 Port, TOptional<FGHFlightPlan> Plan = {});
    void ReturnToHub();
};
