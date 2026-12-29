#pragma once
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourneyCatalog.h"
#include "Shared/GHAction.h"

class AGHGalaxyGameState;
struct FGHInventorySnapshot;
struct FGHSkillDefinition;
struct FGHQuestDefinition;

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
    GALAXYHAVENGAMEPLAY_API EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag,
        int32& After, const UWorld* World = nullptr);
}
