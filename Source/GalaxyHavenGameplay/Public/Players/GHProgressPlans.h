#pragma once

#include "Abilities/GHSkillBook.h"
#include "Economy/GHWallet.h"
#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"

struct FGHSkillDefinition;
struct FGHInventorySnapshot;
struct FGHJournal;

namespace GH::Players
{
    // 客户端查询资格，专服取回通过日志、库存和工单预留检查的候选委托。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanAcceptance(const FGHJournal& Journal, const FGHQuestDefinition* Offer,
        const FGHInventorySnapshot* Bag, FGHQuestLog* Out = nullptr);

    // 只组合两项已经验证的变更，任一项被拒绝时保留两边原值。
    GALAXYHAVENGAMEPLAY_API EGHResult TurnIn(FGHQuestLog& Log, int32 Id, FGHWallet& Wallet, const FString& PlanetId = {});
    GALAXYHAVENGAMEPLAY_API EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet,
        const FGHSkillDefinition* Skill, const FGHQuestLog& Quests);
}
