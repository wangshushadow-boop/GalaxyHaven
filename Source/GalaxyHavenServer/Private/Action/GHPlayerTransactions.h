#pragma once

#include "Action/GHJourneyCommands.h"

class UGHInventoryComponent;
struct FGHInventoryReservation;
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
    // 角色决定动作条件，资产所有者决定扣哪个背包。借用的对象仅在同步试算和提交期间有效。
    struct FInventoryAction
    {
        const AGHPlanetCharacter& Actor;
        const FGHActorAuthority& Owner;
        UGHInventoryComponent& Inventory;

        EGHResult Apply(FTransactionVersions Expected, TFunctionRef<EGHResult(FGHInventorySnapshot&)> Plan,
            TFunctionRef<void()> Commit, TFunctionRef<bool()> Authorized, const FGHInventoryReservation* Pending = nullptr) const;
    };

    EGHResult WithInventory(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C, bool bRequireReach,
        TFunctionRef<EGHResult(FGHInventorySnapshot&)> Plan, TFunctionRef<void()> Commit);
}
