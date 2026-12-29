#pragma once

#include "Shared/GHAction.h"
#include "Production/GHProductionOrder.h"

class AGHFieldStation;
class AGHPlanetCharacter;
class UGHInventoryComponent;
class UGHPlayerSession;
namespace GH::Interaction { struct FOption; }
struct FGHOffer;
struct FWorkTicket;
struct FWorkClaim;
struct FWorkSnapshot;
namespace GH::Journey::Server { struct FContext; }

// 玩家由营地接入，工人由工作板授权。两者按同一份工单和库存结算。
class FGHProductionService
{
public:
    static EGHResult Execute(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C);
    static EGHResult PerformWork(uint64 JobId, AGHPlanetCharacter& Worker);
    static EGHResult ExecuteWork(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot, const FWorkClaim& Claim);

private:
    static EGHResult ProcessWork(UGHPlayerSession& Session, const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot);
    static EGHResult CheckOrderAccess(const GH::Interaction::FOption& Option,
        const UGHPlayerSession& Session, int32 PlaceId, int32 OrderId, EGHOrder Stage);
    static EGHResult CommitOrder(UGHPlayerSession& Session, UGHInventoryComponent& Inventory,
        const AGHFieldStation& Station, int32 PlaceId, EGHAction Action, const FGHOffer* Recipe,
        int32 ExpectedInventory, int32 ExpectedLayout);
};
