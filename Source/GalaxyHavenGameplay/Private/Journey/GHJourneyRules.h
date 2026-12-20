#pragma once
#include "Journey/GHJourneyPlans.h"

// 规则只读调用方提供的已校验目录与调参快照。专服入口始终从自己的世界选取定义。
namespace GH::Journey
{
    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const FGHJourneyCatalog& Catalog);
    TOptional<FPrice> Price(const FGHJourneyDefinition* Line, const UWorld* World);
    EGHResult Exchange(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag, int64& Balance, const UWorld* World);
    EGHResult Recipe(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag, int32& Products, int32& DurationMs,
        const UWorld* World, FGHJournal* Order = nullptr);
    bool OrderFits(const FGHJournal& Order, int32 Item, int32 Limit);
    FString CheckQuantities(const FGHJourneyCatalog& Catalog, TConstArrayView<double> Values);
}
