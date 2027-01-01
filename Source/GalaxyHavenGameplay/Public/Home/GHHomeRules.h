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
    GALAXYHAVENGAMEPLAY_API bool Plan(FDeed& Site, int64& Balance, const FOffer& Offer, const FString& Name, const FString& Peer,
        EGHHomeAction Action, const FString& TemplateId, const FGHPlanetDefinition& Definition, int64 Now);
    GALAXYHAVENGAMEPLAY_API bool Permits(bool bOwner, EGHHomeAccess Access, EGHHomeRight Right);
    GALAXYHAVENGAMEPLAY_API FOffer CurrentOffer();
    GALAXYHAVENGAMEPLAY_API FString PeerName(const FRegistry& Registry, const FDeed& Site, int32 Slot);
}
