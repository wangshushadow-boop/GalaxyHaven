#pragma once

#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"
#include "Planet/GHPlanetCatalog.h"

namespace GH::Quests
{
    GALAXYHAVENGAMEPLAY_API EGHResult CheckAcceptQuest(const FGHQuestLog& Log, int32 OfferId);
    GALAXYHAVENGAMEPLAY_API EGHResult AcceptQuest(FGHQuestLog& Log, const FGHQuestDefinition* Offer,
        int32 InventoryRevision = 0);
    GALAXYHAVENGAMEPLAY_API bool CreditGather(FGHQuestLog& Log, const Inventory::FAmounts& Amounts, int32 Operation,
        EGHPlanetRole Site);
    GALAXYHAVENGAMEPLAY_API bool CreditDefeat(FGHQuestLog& Log, EGHQuestKind Kind, int32 MonsterId,
        int32 Accepted = INDEX_NONE);
    // 交单先确认当前目标已达成，待报酬可全额入账再登记完成。
    EGHResult Claim(FGHQuestLog& Log, int32 Id, TFunctionRef<EGHResult(int32)> Credit);
}
