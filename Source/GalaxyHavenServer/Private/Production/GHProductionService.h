#pragma once

#include "Shared/GHAction.h"

class AGHFieldStation;
class AGHPlanetCharacter;
class UGHInventoryComponent;
class UGHPlayerSession;
class FGHWorkBoard;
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
    static EGHResult ProcessWork(FGHWorkBoard& Board, const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot);
    static EGHResult CommitOrder(UGHPlayerSession& Session, UGHInventoryComponent& Inventory,
        AGHPlanetCharacter& Actor, int32 PlaceId, EGHAction Action, const FGHOffer* Recipe,
        const FWorkSnapshot& Expected, TFunctionRef<bool(const AGHFieldStation&)> Authorized);
};
