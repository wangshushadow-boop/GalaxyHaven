#pragma once

#include "Galaxy/GHPlanetTravel.h"

class FGHPortAuthority
{
public:
    static void Submit(UGHPlanetTravel& Travel, const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target,
        int32 Material, int32 Quantity, FGHAssetVersion Assets, int64 Deed);
};
