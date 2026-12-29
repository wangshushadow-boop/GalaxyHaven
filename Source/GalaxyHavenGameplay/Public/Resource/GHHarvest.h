#pragma once

#include "Shared/GHResult.h"

struct FGHInventorySnapshot;

namespace GH::Resource
{
    GALAXYHAVENGAMEPLAY_API EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag,
        int32& After, const UWorld* World);
}
