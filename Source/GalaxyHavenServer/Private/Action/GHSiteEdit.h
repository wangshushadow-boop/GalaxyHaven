#pragma once

#include "Action/GHActorIntent.h"

class AGHGalaxyGameState;
enum class EGHHomeRight : uint8;

// 施工和地形共用同一提交条件。暂存实体、查询库存预留之后才是最后可撤回点。
struct FGHSiteEdit
{
    const FGHActorAuthority& Author;
    EGHHomeRight Right;

    bool operator()() const;
    bool Save(const AGHGalaxyGameState& State) const;
};
