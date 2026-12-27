#pragma once
#include "Journey/GHJourneyPlans.h"

// 读取已校验的目录与调参快照，余额变更只写入调用方的候选值。
namespace GH::Journey
{
    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const FGHJourneyCatalog& Catalog);
    bool OrderFits(const FGHProductionOrder& Order, int32 Item, int32 Limit);
    EGHOrder FinishOrder(EGHOrder Stage, bool bFacilityAvailable);
    EGHResult ApplyBalance(int64& Balance, int64 Delta);
    FString CheckQuantities(const FGHJourneyCatalog& Catalog, TConstArrayView<double> Values);
}
