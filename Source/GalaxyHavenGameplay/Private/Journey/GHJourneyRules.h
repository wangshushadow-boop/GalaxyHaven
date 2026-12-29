#pragma once
#include "Journey/GHJourneyPlans.h"

// 读取已校验的目录与调参快照。
namespace GH::Journey
{
    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const FGHJourneyCatalog& Catalog);
    FString CheckQuantities(const FGHJourneyCatalog& Catalog, TConstArrayView<double> Values);
}
