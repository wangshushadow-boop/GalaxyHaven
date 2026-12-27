#pragma once

#include "CoreMinimal.h"

namespace GH::Planet
{
    enum class EResourceRoute : uint8 { Wood, Copper };

    // 初始采集路线从台地出发。采伐只改变树木的会话状态，不会换路或补树。
    struct FResourceRoute
    {
        EResourceRoute Kind;
        TArray<FVector> PointsM;
        TArray<int32> TreeIds;
        double LengthM = 0.;
    };
}
