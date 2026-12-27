#pragma once

#include "CoreMinimal.h"
#include "GHJourneyCommand.generated.h"

UENUM()
enum class EGHAction : uint8
{
    // 日志按数值记录操作，未分配的编号不接受请求。
    Open = 0, Harvest = 1, Mine = 2, Collect = 4, Wear = 6, Remove = 7, BuildMill = 8,
    Accept = 9, Hunt = 10, TurnIn = 12, Loot = 13, Learn = 18, Dash = 19,
    Charge = 20, ReleaseCharge = 21, CancelCharge = 22, Mount = 23, Dismount = 24,
    Guard = 25, MultiHit = 26, Trade = 27, StartRecipe = 28, CraftRecipe = 29, StockCraft = 30
};

UENUM()
enum class EGHResult : uint8
{
    Success, Invalid, Stale, TooFar, NoRoom, Missing, Busy, NotReady, Depleted, Funds,
    Already, Cooldown, NoTarget, NoFloor, Blocked, Exhausted, WalletLimit
};
