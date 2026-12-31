#pragma once

#include "Action/GHActorIntent.h"

class UGHPlayerSession;

// 命中、持续伤害和反击沿用原操作者。只有命中时已绑定的玩家才有收益资格。
struct GALAXYHAVENGAMEPLAY_API FGHCombatSource
{
    FGHCombatSource() = default;
    explicit FGHCombatSource(AGHPlanetCharacter& Player);
    AGHPlanetCharacter* Current() const;
    AGHPlanetCharacter* Recipient() const { return Binding ? Current() : nullptr; }
    bool operator==(const FGHCombatSource&) const = default;

    FGHActorIntent Actor;
    TWeakObjectPtr<UGHPlayerSession> Session;
    uint32 Binding = 0;
};
