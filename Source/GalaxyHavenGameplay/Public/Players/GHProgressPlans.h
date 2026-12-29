#pragma once

#include "Abilities/GHSkillBook.h"
#include "Economy/GHWallet.h"
#include "Shared/GHResult.h"
#include "Quest/GHQuestProgress.h"

struct FGHSkillDefinition;

namespace GH::Players
{
    // 只组合两项已经验证的变更，任一项被拒绝时保留两边原值。
    GALAXYHAVENGAMEPLAY_API EGHResult TurnIn(FGHQuestProgress& Quest, FGHWallet& Wallet);
    GALAXYHAVENGAMEPLAY_API EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet, const FGHSkillDefinition* Skill);
}
