#pragma once

#include "CoreMinimal.h"

namespace GH::Building
{
    // 墙格和积木共用定额减伤。由调用方校验当前耐久和原始伤害。
    inline int32 ApplyMaterialDamage(int32 HP, int32 Damage, int32 Reduction)
    {
        const int32 Loss = FMath::Max(0, Damage - Reduction);
        return FMath::Max(0, HP - Loss);
    }
}
