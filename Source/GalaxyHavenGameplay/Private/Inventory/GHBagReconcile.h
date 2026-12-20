#pragma once

#include "Inventory/GHBagSlots.h"

namespace GH::Pack
{
    // 同一笔材料结算和装备产出共用候选格位。任一步失败都保留原布局和实例序号。
    bool ReconcileMaterials(FGHBagLayout& Layout, const TArray<int32>& Totals, bool bCraftSurveyPack);
}
