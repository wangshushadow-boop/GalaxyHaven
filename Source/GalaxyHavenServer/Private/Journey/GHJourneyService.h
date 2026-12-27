#pragma once
#include "Journey/GHJourney.h"

namespace GH::Journey::Server { struct FContext; struct FChange; }
class UGHInventoryComponent;
class AGHPlanetCharacter;
struct FGHInventorySnapshot;
struct FWorkTicket;
struct FWorkSnapshot;
struct FWorkClaim;

class FGHJourneyService
{
public:
    static EGHResult Decide(UGHJourney& Session, const FGHJourneyRequest& Intent);
    static EGHResult PerformWork(uint64 JobId, AGHPlanetCharacter& Worker);
    static EGHResult ExecuteWork(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot, const FWorkClaim& Claim);

private:
    static EGHResult ProcessWork(UGHJourney& Session, const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot);
    static EGHResult CommitOrder(UGHJourney& Session, UGHInventoryComponent& Inventory,
        FGHInventorySnapshot&& Bag, FGHProductionOrder&& Order, int32 ExpectedInventory, int32 ExpectedLayout);
    static EGHResult Commit(UGHJourney& Session, const GH::Journey::Server::FContext& Context,
        GH::Journey::Server::FChange& Change);
};
