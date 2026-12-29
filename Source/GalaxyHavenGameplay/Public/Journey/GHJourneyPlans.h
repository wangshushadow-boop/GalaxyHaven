#pragma once
#include "Shared/GHAction.h"

class AGHGalaxyGameState;
struct FGHOffer;
struct FGHSkillDefinition;
struct FGHQuestDefinition;

namespace GH::Journey
{
    // 两端按同一规则选择目录。条目只在本次查询和结算中借用。
    struct FSelection
    {
        EGHResult Result = EGHResult::Success;
        int32 Version = 0;
        const FGHOffer* Line = nullptr;
        const FGHQuestDefinition* Quest = nullptr;
        const FGHSkillDefinition* Skill = nullptr;
    };
    GALAXYHAVENGAMEPLAY_API FSelection SelectDefinition(const AGHGalaxyGameState& State, EGHAction Action,
        int32 Id, TOptional<int32> ExpectedVersion = {});
}
