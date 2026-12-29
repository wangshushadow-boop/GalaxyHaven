#pragma once

#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"

namespace GH::Quests
{
    GALAXYHAVENGAMEPLAY_API EGHResult CheckAcceptQuest(const FGHQuestProgress& Quest, int32 OfferId);
    GALAXYHAVENGAMEPLAY_API EGHResult AcceptQuest(FGHQuestProgress& Quest, const FGHQuestDefinition* Offer,
        int32 InventoryRevision = 0);
    GALAXYHAVENGAMEPLAY_API bool CreditGather(FGHQuestProgress& Quest, const Inventory::FAmounts& Amounts, int32 Operation);
    GALAXYHAVENGAMEPLAY_API bool CreditDefeat(FGHQuestProgress& Quest, EGHQuestKind Kind, int32 MonsterId);
    // 交单先确认当前目标已达成，待报酬可全额入账再登记完成。
    EGHResult CheckClaim(const FGHQuestProgress& Quest);
}
