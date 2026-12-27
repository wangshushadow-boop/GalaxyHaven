#pragma once

#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Journey::Server
{
    enum class ERoute : uint8
    {
        Invalid, Camp, Melee, Training, Movement,
        Resource, Production, Equipment, Progress, Learning, Trade, StockCraft
    };

    // 请求、日志与目录条目只在本次同步调用中借用。
    struct FContext
    {
        AGHPlanetCharacter& Player;
        const AGHGalaxyGameState& State;
        const FGHJourneyRequest& Intent;
        const FGHJournal& Journal;
        FSelection Selection;
    };

    struct FMillSite
    {
        int32 FloorId = 0;
        FTransform Transform;
        TArray<int32> Supports;
    };

    // 玩家从请求取版本，工人从认领时锁定的快照取版本。无库存操作可省略库存和布局。
    struct FTransactionVersions
    {
        EGHAction Action = EGHAction::Open;
        int32 Journal = 0;
        int32 Inventory = 0;
        int32 Layout = 0;
    };

    // 只准备本次操作涉及的候选值。采集、穿戴等无需复制工单和历史委托。
    struct FChange
    {
        UGHInventoryComponent* Inventory = nullptr;
        TOptional<FGHInventorySnapshot> Bag;
        TOptional<FGHProductionOrder> Order;
        TOptional<FGHQuestProgress> Quest;
        TOptional<FGHWallet> Wallet;
        TOptional<FGHSkillBook> Skills;
        TOptional<FMillSite> Mill;
        TOptional<int32> Remaining;
        bool bCollectLoot = false;
    };

    AGHFieldStation* SelectOrderStation(const FGHJournal& Journal, EGHAction Action);
    EGHResult CheckOrderAccess(const AGHPlanetCharacter& Actor, const AGHFieldStation* Station,
        const FGHJournal& Journal, int32 OrderId, EGHOrder Stage);
    // 调用方先复核操作者、工位和版本。开工与领取只修改本次候选工单和库存。
    EGHResult PlanOrder(const AGHFieldStation& Station, FGHProductionOrder& Order, EGHAction Action,
        const FSelection& Selection, FGHInventorySnapshot& Bag, const UWorld* World);
    EGHResult PlanProduction(const FContext& C, FChange& Change);
    EGHResult ExecuteMotion(ERoute Kind, AGHPlanetCharacter& Player, const FGHJourneyRequest& Intent,
        AGHFieldStation* Camp, const FGHSkillBook& Skills);
    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action);
    ERoute Route(EGHAction Action);
    bool JournalMatches(FTransactionVersions Expected, const FGHJournal& Journal);
    bool TransactionMatches(FTransactionVersions Expected, const FGHJournal& Journal, const FGHInventorySnapshot* Bag);
    bool IsTransaction(ERoute Kind);
    EGHResult CampAction(const FContext& C, AGHFieldStation*& Opened);
    EGHResult Plan(ERoute Kind, const FContext& Context, FChange& Change);
}
