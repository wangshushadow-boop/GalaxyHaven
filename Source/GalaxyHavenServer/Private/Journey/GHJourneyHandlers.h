#pragma once

#include "Journey/GHJourney.h"
#include "Inventory/GHInventoryComponent.h"

class AGHGalaxyGameState;
namespace GH::Building { struct FPiece; }

namespace GH::Journey::Server
{
    enum class ERoute : uint8
    {
        Invalid, Camp, Melee, Training, Movement,
        Resource, Production, Equipment, Progress, Learning, Trade, StockCraft
    };

    // 处理器只借用已校验的世界与本次请求。私人队列和计时器只在服务中提交。
    struct FContext
    {
        AGHPlanetCharacter& Player;
        const AGHGalaxyGameState& State;
        const FGHJourneyRequest& Intent;
        const FGHJournal& Journal;
        bool bAtMill;
    };

    struct FChange
    {
        FGHJournal Next;
        TOptional<FGHInventorySnapshot> Bag;
        const GH::Building::FPiece* Floor = nullptr;
        FTransform MillTransform;
        TArray<int32> MillSupports;
        int32 Remaining = 0;
        bool bAtMill = false;
    };

    ERoute Route(EGHAction Action);
    bool JournalMatches(const FGHJourneyRequest& Intent, const FGHJournal& Journal);
    bool IsTransaction(ERoute Kind);
    EGHResult Execute(ERoute Kind, const FContext& Context, AGHFieldStation*& Opened);
    EGHResult Plan(ERoute Kind, const FContext& Context, const FGHInventorySnapshot& Current, FChange& Change);
}
