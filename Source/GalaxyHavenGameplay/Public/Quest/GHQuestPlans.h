#pragma once

#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"
#include "Planet/GHPlanetCatalog.h"

struct FGHInventorySnapshot;
struct FGHJournal;

namespace GH::Quests
{
    GALAXYHAVENGAMEPLAY_API EGHResult CheckAcceptQuest(const FGHQuestLog& Log, int32 OfferId);
    GALAXYHAVENGAMEPLAY_API EGHResult AcceptQuest(FGHQuestLog& Log, const FGHQuestDefinition* Offer,
        int32 InventoryRevision = 0);
    // 装货与退货均只修改候选背包和日志，由玩家事务统一提交。
    GALAXYHAVENGAMEPLAY_API EGHResult LoadFreight(const FGHJournal& Journal, const FGHQuestDefinition& Offer,
        const FString& PlanetId, FGHInventorySnapshot& Bag, FGHQuestLog& Out);
    GALAXYHAVENGAMEPLAY_API EGHResult ReturnFreight(FGHQuestLog& Log, int32 Id, const FString& PlanetId,
        FGHInventorySnapshot& Bag);
    GALAXYHAVENGAMEPLAY_API bool CreditCraft(FGHQuestLog& Log, uint8 Material, int32 Quantity);
    GALAXYHAVENGAMEPLAY_API bool CreditGather(FGHQuestLog& Log, const Inventory::FAmounts& Amounts, int32 Operation,
        EGHPlanetRole Site);
    GALAXYHAVENGAMEPLAY_API bool CreditDefeat(FGHQuestLog& Log, EGHQuestKind Kind, int32 MonsterId,
        int32 Accepted = INDEX_NONE);
    // 交单先确认当前目标已达成，待报酬可全额入账再登记完成。
    EGHResult Claim(FGHQuestLog& Log, int32 Id, const FString& PlanetId, TFunctionRef<EGHResult(int32)> Credit);
}
