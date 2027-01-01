#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Facility/GHFieldStation.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Tests/GHWorkRequest.h"

namespace GH::WorkTests
{
    inline auto AtCamp(UWorld& World)
    {
        TArray<FParticipant, TInlineAllocator<2>> Players;
        for (auto It = World.GetPlayerControllerIterator(); It; ++It)
        {
            auto* PC = It->Get();
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Pawn || !Pawn->GetPlayerState() || Pawn->Health() <= 0) continue;
            auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
            auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
            if (Session && Bag && IsValid(Session->State().Camp))
                Players.Add({Pawn->GetPlayerState()->GetPlayerId(), Pawn, Session, Bag});
        }
        if (Players.Num() == 2 && Players[0].Id > Players[1].Id) Players.Swap(0, 1);
        return Players;
    }

    inline void Hire(FGHSessionSnapshot& Saved, const FGHPlayerInventory& Stock)
    {
        auto& Farm = Saved.Journal.Production.Farm;
        Farm.Field.bBuilt = Farm.bHired = true;
        Farm.ChangedAt = 1;
        Farm.MaterialLimit = Stock.Snapshot.MaterialLimit;
    }
}
#endif
