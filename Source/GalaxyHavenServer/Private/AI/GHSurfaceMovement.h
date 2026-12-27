#pragma once

#include "AI/GHSurfaceTraversal.h"

class AGHWildBeast;

namespace GH::AI
{
    struct FSurfaceStep
    {
        FVector StartCm, EndCm, Facing;
        double TravelCm; // 实际采用的切向长度
    };

    // 试探与实际移动使用同一套规则，只有提交选中的步子才会改变姿态。
    TOptional<FSurfaceStep> ProbeStep(const FTraversalContext& Context, const AGHWildBeast& Beast,
        const FVector& Forward, double TravelCm, ESurfaceUse Use, TFunctionRef<bool(const FVector&)> IsClear);

    bool CommitStep(AGHWildBeast& Beast, const FSurfaceStep& Step);
}
