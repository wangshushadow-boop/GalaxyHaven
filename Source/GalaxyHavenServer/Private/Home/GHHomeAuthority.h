#pragma once

#include "Home/GHHome.h"

class FGHHomeAuthority
{
public:
    static void Submit(UGHHomeComponent& Home, const FGHActorIntent& Actor, uint32 Binding, const FString& Id,
        EGHHomeAction Action, const FString& TemplateId, int64 Revision, int32 Journal);
};
