#pragma once

#include "Journey/GHJourneyHandlers.h"

struct FGHInventorySnapshot;

namespace GH::Players
{
    // 玩家从请求取版本，工人从认领时锁定的快照取版本。无库存操作可省略库存和布局。
    struct FTransactionVersions
    {
        EGHAction Action = EGHAction::Open;
        int32 Journal = 0;
        int32 Inventory = 0;
        int32 Layout = 0;
    };

    bool JournalMatches(FTransactionVersions Expected, const FGHJournal& Journal);
    bool TransactionMatches(FTransactionVersions Expected, const FGHJournal& Journal, const FGHInventorySnapshot* Bag);
    EGHResult CheckTransaction(const GH::Journey::Server::FContext& C, const FGHInventorySnapshot* Current, bool bRequireReach);
    // 领域只改候选背包。库存版本再次核对成功后，才一起发布对应权益。
    EGHResult WithInventory(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C, bool bRequireReach,
        TFunctionRef<EGHResult(FGHInventorySnapshot&)> Plan, TFunctionRef<void()> Commit);
}
