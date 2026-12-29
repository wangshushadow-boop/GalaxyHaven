#pragma once

#include "CoreMinimal.h"

struct FGHInventorySnapshot;
struct FGHJournal;

namespace GH::Debug
{
    FString ValidateLimits(const FGHInventorySnapshot& Stock, const FGHJournal& Journal, int32 WoodLimit, int32 MaterialLimit);
    FString ValidateBusiness(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World);
}
