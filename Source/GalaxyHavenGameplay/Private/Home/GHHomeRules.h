#pragma once

#include "Home/GHHomeStore.h"

struct FGHPlanetDefinition;

namespace GH::Home
{
    struct FOffer
    {
        int32 Rent, Price, Days;
    };

    // 仅计算候选产权与费用。调用方在事务成功后发布候选。
    bool Plan(FDeed& Site, int64& Balance, const FOffer& Offer, const FString& Name, const FString& Peer,
        EGHHomeAction Action, const FString& TemplateId, const FGHPlanetDefinition& Definition, int64 Now);
    bool Permits(bool bOwner, EGHHomeAccess Access, EGHHomeRight Right);
}
