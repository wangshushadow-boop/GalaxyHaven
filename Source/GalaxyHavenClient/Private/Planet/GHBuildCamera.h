#pragma once

#include "CoreMinimal.h"

namespace GH::Planet
{
    // 位置由相机本身持有。施工视角独立于角色朝向，输入按帧合并后再做地形碰撞。
    struct FBuildCamera
    {
        FVector Heading = FVector::ZeroVector;
        double Elevation = 0.;
        FVector PendingMove = FVector::ZeroVector;
        FVector ZoomTravel = FVector::ZeroVector;
        bool bDetached = false;

        bool Active() const { return !Heading.IsZero(); }
        void Reset() { *this = {}; }
    };
}
