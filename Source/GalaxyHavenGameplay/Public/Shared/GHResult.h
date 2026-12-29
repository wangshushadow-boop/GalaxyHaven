#pragma once

#include "CoreMinimal.h"
#include "GHResult.generated.h"

UENUM()
enum class EGHResult : uint8
{
    Success, Invalid, Stale, TooFar, NoRoom, Missing, Busy, NotReady, Depleted, Funds,
    Already, Cooldown, NoTarget, NoFloor, Blocked, Exhausted, WalletLimit, DeliveryBlocked, InventoryLimit, JournalLimit
};
