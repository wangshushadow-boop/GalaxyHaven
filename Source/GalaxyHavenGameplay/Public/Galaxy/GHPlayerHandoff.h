#pragma once

#include "Galaxy/GHTransit.h"

class AGHInventoryPlayerController;
class AGHHomeScene;

struct GALAXYHAVENGAMEPLAY_API FGHPlayerHandoff
{
    DECLARE_DELEGATE_RetVal_OneParam(bool, FArrival, AGHInventoryPlayerController&);
    DECLARE_DELEGATE_RetVal_TwoParams(bool, FLand, AGHInventoryPlayerController&, AGHHomeScene&);
    static FArrival CommitLanding;
    static FLand Land;

    AGHInventoryPlayerController& PC;
    int32 SlotId = INDEX_NONE;
    FGuid FlightId{};
    TOptional<FGHFlightPlan> FlightPlan{};

    FText Join(const FString& Ticket);
    bool CanCommit() const;
    bool Leave();
    void Transfer(const FString& Planet, int32 Port, TOptional<FGHFlightPlan> Plan = {});
    void ReturnToHub();
};
