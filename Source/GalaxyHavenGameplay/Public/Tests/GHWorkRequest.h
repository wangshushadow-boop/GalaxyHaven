#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHOfferCatalog.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::WorkTests
{
    inline constexpr int32 SawPlank = 2001;

    struct FParticipant
    {
        int32 Id;
        AGHPlanetCharacter* Pawn;
        UGHPlayerSession* Session;
        UGHInventoryComponent* Bag;

        FGHJourneyRequest Request(EGHAction Action, int32 RequestId = 0) const
        {
            const auto& J = Session->State();
            const auto& Order = J.Production.Places[0].Order;
            FGHJourneyRequest Intent;
            Intent.Motion.Capture(*Pawn);
            Intent.Action = Action;
            Intent.Id = RequestId;
            Intent.Journal = J.Revision;
            Intent.OrderId = Order.Id;
            Intent.OrderStage = Order.Stage;
            Intent.Inventory = Bag->GetSnapshot().Revision;
            Intent.Layout = Bag->GetSnapshot().Layout.Version;
            if (Action == EGHAction::StartRecipe)
            {
                auto* World = Session->GetWorld();
                Intent.DefinitionId = SawPlank;
                Intent.CatalogVersion = Journey::SelectDefinition(*World->GetGameState<AGHGalaxyGameState>(), Action, SawPlank).Version;
                Intent.PriceVersion = Offers::QuoteVersion(Action, World, Intent.CatalogVersion);
            }
            return Intent;
        }

        void Restore(FGHSessionSnapshot Saved, FGHPlayerInventory Stock) const
        {
            Bag->RestorePlayer(MoveTemp(Stock));
            Session->RestorePlayer(MoveTemp(Saved));
            Bag->BindEquipment(*Pawn);
        }
    };
}
#endif
