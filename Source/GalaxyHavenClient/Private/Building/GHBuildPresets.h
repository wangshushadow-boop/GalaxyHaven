#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::BuildPresets
{
    inline constexpr int32 Count = 3;
    FText Name(int32 Index);

    // 依次为平板、门框、台阶。排数、方向和长度仅用于平板。
    FBlueprintDesign Make(int32 Index, int32 MaterialIndex, int32 Rows = 5, bool bVertical = false, int32 LengthCm = 200);
    bool ReadPlate(const FBlueprintDesign& Design, int32& Rows, bool& bVertical, int32& LengthCm);
    bool Recolor(FBlueprintDesign& Design, int32 MaterialIndex);
}
