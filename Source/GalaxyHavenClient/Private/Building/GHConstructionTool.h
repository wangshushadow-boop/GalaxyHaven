#pragma once

#include "Building/GHConstruction.h"
#include "Building/GHBuildGesture.h"
#include "Building/GHBlueprintPreview.h"
#include "Building/GHBuildingSection.h"

namespace GH::Building
{
    // 组合沿用命中面和转向。这里只持有本地意图，构件清单每次从共享预览取得。
    struct FConstructionTool
    {
        EGHBuildRecipe Mode = EGHBuildRecipe::Single;
        int32 Turns = 0;
        bool bSection = true;
        int32 FocusLevel = AutoLevel;
        int32 FocusId = 0;
        FBuildingSection Section;
        FBlueprintPreview Outlines;
        bool HasRecipe() const { return Mode != EGHBuildRecipe::Single; }
    };
}
