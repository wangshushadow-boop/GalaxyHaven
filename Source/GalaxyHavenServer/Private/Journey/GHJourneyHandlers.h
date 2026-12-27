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

    EGHResult PlanProduction(const FContext& C, FChange& Change);
    EGHResult ExecuteMotion(ERoute Kind, AGHPlanetCharacter& Player, const FGHJourneyRequest& Intent,
        AGHFieldStation* Camp, const FGHSkillBook& Skills);
    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action);
    ERoute Route(EGHAction Action);
    bool JournalMatches(const FGHJourneyRequest& Intent, const FGHJournal& Journal);
    bool IsTransaction(ERoute Kind);
    EGHResult CampAction(const FContext& C, AGHFieldStation*& Opened);
    EGHResult Plan(ERoute Kind, const FContext& Context, FChange& Change);
}
