#pragma once
#include "Journey/GHJourney.h"
#include "Journey/GHJourneyCatalog.h"
#include "Inventory/GHInventoryComponent.h"

struct FGHQuestDefinition;

// 客户端可用同一报价和配方预览，服务端始终从自己的快照重新计算。
namespace GH::Journey
{
    inline constexpr int32 RulesVersion = 1;
    struct FPrice
    {
        Inventory::EResource Item;
        int32 Quantity;
        int64 Coins;
    };
    FString Validate(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World);
    GALAXYHAVENGAMEPLAY_API int64 QuoteVersion(EGHAction Action, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API int32 DefaultId(EGHAction Action);
    GALAXYHAVENGAMEPLAY_API bool MatchesAction(EGHAction Action, const FGHJourneyDefinition& Entry);
    GALAXYHAVENGAMEPLAY_API const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API TOptional<FPrice> Price(int32 Id, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult Exchange(int32 Id, FGHInventorySnapshot& Bag, int64& Balance, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult Recipe(int32 Id, FGHInventorySnapshot& Bag, int32& Products, int32& DurationMs, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult StartOrder(const FGHJourneyDefinition* Line, int32 FacilityId,
        FGHInventorySnapshot& Bag, FGHJournal& Order, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult CollectOrder(const FGHJournal& Order, FGHInventorySnapshot& Bag);
    GALAXYHAVENGAMEPLAY_API TOptional<FPrice> Price(EGHAction Action, const UWorld* World=nullptr);
    GALAXYHAVENGAMEPLAY_API EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After, const UWorld* World=nullptr);
    GALAXYHAVENGAMEPLAY_API EGHResult AcceptQuest(FGHJournal& State, const FGHQuestDefinition* Offer);
    GALAXYHAVENGAMEPLAY_API bool CreditDefeat(FGHJournal& State, int32 MonsterId);
    GALAXYHAVENGAMEPLAY_API EGHResult TurnIn(FGHJournal& State);
    GALAXYHAVENGAMEPLAY_API EGHResult Learn(FGHJournal& State, int32 SkillId, const UWorld* World);
}
