#pragma once

#include "CoreMinimal.h"

struct FGHInventorySnapshot;
struct FGHProductionOrder;

namespace GH::Debug
{
    FString ValidateLimits(const FGHInventorySnapshot& Stock, const FGHProductionOrder& Order, int32 WoodLimit, int32 MaterialLimit);
    FString ValidateBusiness(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World);
}
