#pragma once

#include "Journey/GHJourneyHandlers.h"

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
}

// 各领域负责计算，涉及玩家多项权益的变更在这里一起提交。
class FGHPlayerTransactions
{
public:
    static EGHResult Execute(UGHPlayerSession& Session, GH::Journey::Server::ERoute Kind,
        const GH::Journey::Server::FContext& Context);
};
