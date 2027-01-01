#pragma once

#include "Coop/GHCoopComponent.h"

class FGHCoopAuthority
{
public:
    static void Submit(UGHCoopComponent& Panel, const FGHActorIntent& Actor, const FGHCoopIntent& Intent);
};
