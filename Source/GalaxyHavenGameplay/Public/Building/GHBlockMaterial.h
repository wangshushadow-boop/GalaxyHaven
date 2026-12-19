#pragma once

#include "Building/GHBlockTypes.h"
#include "Inventory/GHMaterials.h"

class UWorld;

namespace GH::Building::Block
{
    GALAXYHAVENGAMEPLAY_API Inventory::EResource Resource(uint8 Material);
    GALAXYHAVENGAMEPLAY_API double MassKg(uint8 Material);
    GALAXYHAVENGAMEPLAY_API double CapacityKN(uint8 Material);
    GALAXYHAVENGAMEPLAY_API int32 MaxHP(uint8 Material, const UWorld* World = nullptr);

    GALAXYHAVENGAMEPLAY_API int32 DamageReduction(uint8 Material);

    // 只接收仍存在的实心格。负值表示输入非法，零表示本次伤害应清除该格。
    GALAXYHAVENGAMEPLAY_API int32 RemainingHP(uint8 Material, int32 HP, int32 Damage, const UWorld* World = nullptr);

    // 输入为按格号升序去重的实际变化，修理传入一格同材质的记录。扣料为负，失败不修改输出。
    GALAXYHAVENGAMEPLAY_API bool PlanCost(ETool Tool, TConstArrayView<FChange> Changes, Inventory::FAmounts& Out);
}
