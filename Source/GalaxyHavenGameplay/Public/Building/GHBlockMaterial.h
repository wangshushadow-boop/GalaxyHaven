#pragma once

#include "Building/GHBlockTypes.h"

class UWorld;

namespace GH::Building::Block
{
    GALAXYHAVENGAMEPLAY_API bool IsWood(uint8 Material);
    GALAXYHAVENGAMEPLAY_API int32 MaxHP(uint8 Material, const UWorld* World = nullptr);

    GALAXYHAVENGAMEPLAY_API int32 DamageReduction(uint8 Material);

    // 负值表示输入非法，零表示方材被击毁。
    GALAXYHAVENGAMEPLAY_API int32 RemainingHP(uint8 Material, int32 HP, int32 Damage, const UWorld* World = nullptr);
}
