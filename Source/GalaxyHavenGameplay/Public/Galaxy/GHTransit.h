#pragma once

#include "CoreMinimal.h"
#include "Galaxy/GHTransitRules.h"
#include "GHTransit.generated.h"

UENUM()
enum class EGHRoute : uint8 { Shuttle, Ship, Gate, Freight };

UENUM()
enum class EGHPortAction : uint8 { BuyShip, Refuel, Load, Unload, BuildGate, RemoveGate };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHShipState
{
    GENERATED_BODY()
    UPROPERTY() bool bOwned = false;
    UPROPERTY() int32 Fuel = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Quantity = 0;

    bool Valid(int32 MaterialCount) const
    {
        return (bOwned || (!Fuel && !Quantity)) && Fuel >= 0 && Fuel <= GH::Transit::Tank &&
            (Quantity == 0 ? Material == INDEX_NONE :
                Quantity > 0 && Quantity <= GH::Transit::Hold && Material >= 0 && Material < MaterialCount);
    }
};

// Quantity 为整票随身载荷，Material 为单品货舱的材料。费用和准入由专服独立计算。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHFlightPlan
{
    GENERATED_BODY()
    UPROPERTY() EGHRoute Route = EGHRoute::Shuttle;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int64 FromRevision = 0;
    UPROPERTY() int64 ToRevision = 0;
};

struct FGHInventorySnapshot;
struct FGHJournal;

namespace GH::Transit
{
    GALAXYHAVENGAMEPLAY_API int32 Payload(const FGHInventorySnapshot& Bag, const FGHJournal& Journal);
    GALAXYHAVENGAMEPLAY_API FQuote Quote(EGHRoute Route, const FString& Origin, const FString& Destination, int32 Quantity);
}
