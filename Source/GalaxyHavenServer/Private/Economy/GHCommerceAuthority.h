#pragma once

#include "Economy/GHCommerce.h"

class FGHCommerceAuthority
{
public:
    static void Submit(UGHCommerceComponent& Panel, const FGHActorIntent& Actor, const FGHCommerceRequest& Intent);
};
