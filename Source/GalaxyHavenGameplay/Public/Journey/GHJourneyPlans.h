#pragma once
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourneyCatalog.h"
#include "Journey/GHJourneyCommand.h"
#include "Journey/GHJourneyState.h"

class AGHGalaxyGameState;
struct FGHInventorySnapshot;
struct FGHSkillDefinition;

// 客户端可用同一报价和配方预览，服务端始终从自己的快照重新计算。
namespace GH::Journey
{
    // 两端按同一规则选择目录。条目只在本次查询和结算中借用。
    struct FSelection
    {
        EGHResult Result = EGHResult::Success;
        int32 Version = 0;
        const FGHJourneyDefinition* Line = nullptr;
        const FGHQuestDefinition* Quest = nullptr;
        const FGHSkillDefinition* Skill = nullptr;
    };
    GALAXYHAVENGAMEPLAY_API FSelection SelectDefinition(const AGHGalaxyGameState& State, EGHAction Action,
        int32 Id, TOptional<int32> ExpectedVersion = {});

    inline constexpr int32 RulesVersion = 1;
    FString Validate(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World);
    // 接单和学习传入已核对的目录版本，交易和生产各有独立调价版本。
    GALAXYHAVENGAMEPLAY_API int64 QuoteVersion(EGHAction Action, const UWorld* World, int32 CatalogVersion = 0);
    GALAXYHAVENGAMEPLAY_API bool MatchesAction(EGHAction Action, const FGHJourneyDefinition& Entry);
    GALAXYHAVENGAMEPLAY_API const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult InventoryResult(Inventory::EChange Change);
    GALAXYHAVENGAMEPLAY_API EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag,
        int32& After, const UWorld* World = nullptr);

    struct FPrice
    {
        Inventory::EResource Item;
        int32 Quantity;
        int64 Coins;
    };
    GALAXYHAVENGAMEPLAY_API TOptional<FPrice> Price(const FGHJourneyDefinition* Line, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult Exchange(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag,
        int64& Balance, const UWorld* World);

    GALAXYHAVENGAMEPLAY_API EGHResult Recipe(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API bool CanStartOrder(EGHOrder Stage);
    GALAXYHAVENGAMEPLAY_API bool CanCollectOrder(EGHOrder Stage);
    // 开工与领取同时修改候选库存和候选工单，任何一项失败都保留原值。
    GALAXYHAVENGAMEPLAY_API EGHResult StartOrder(const FGHJourneyDefinition* Line, int32 FacilityId,
        FGHInventorySnapshot& Bag, FGHProductionOrder& Order, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult CollectOrder(FGHProductionOrder& Order, FGHInventorySnapshot& Bag);

    GALAXYHAVENGAMEPLAY_API EGHResult CheckAcceptQuest(const FGHQuestProgress& Quest, int32 OfferId);
    GALAXYHAVENGAMEPLAY_API EGHResult AcceptQuest(FGHQuestProgress& Quest, const FGHQuestDefinition* Offer);
    GALAXYHAVENGAMEPLAY_API bool CreditDefeat(FGHQuestProgress& Quest, EGHQuestKind Kind, int32 MonsterId);
    GALAXYHAVENGAMEPLAY_API EGHResult TurnIn(FGHQuestProgress& Quest, FGHWallet& Wallet);
    GALAXYHAVENGAMEPLAY_API EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet, const FGHSkillDefinition* Skill);
}
