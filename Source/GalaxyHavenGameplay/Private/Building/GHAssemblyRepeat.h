#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    // End 是原稿坐标中最后一份的有符号偏移，单位为份。只展开局部成员，现场承载和计价仍交 PlanBlueprint。
    EPlacement RepeatAssembly(const FBlueprintDesign& Source, const FPiece& Anchor, int32 Quarters, bool bMirror,
        FVector Eye, FVector Aim, FVector EndAim, FIntPoint& End, FBlueprintDesign& Result);
}
