#pragma once

#include "CoreMinimal.h"

namespace GH::Debug
{
    // 只广播本机正在预览的候选。监控页关闭时没有消费者。
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FPlacementPreview,const UWorld&,int32,const FVector&);
    inline FPlacementPreview PlacementPreview;
    inline void ObservePlacement(const UWorld& World, int32 Guide, const FVector& Position)
    {
        PlacementPreview.Broadcast(World,Guide,Position);
    }
}
