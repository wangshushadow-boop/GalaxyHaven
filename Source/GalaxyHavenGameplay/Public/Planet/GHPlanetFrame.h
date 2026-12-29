#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace GH::Planet
{
    // Entry 地图中每个世界只装配一颗星。厘米用于 UE，星心局部米用于地貌与规则库。
    struct GALAXYHAVENGAMEPLAY_API FPlanetFrame
    {
        FVector CenterCm{0., 0., 100000.};

        FVector ToWorld(FVector LocalM) const { return CenterCm + LocalM * 100.; }
        FVector ToLocal(FVector WorldCm) const { return (WorldCm - CenterCm) * .01; }
        FBox ToWorld(const FBox& LocalM) const
        {
            return LocalM.IsValid ? FBox(ToWorld(LocalM.Min), ToWorld(LocalM.Max)) : FBox(ForceInit);
        }
        FBox ToLocal(const FBox& WorldCm) const
        {
            return WorldCm.IsValid ? FBox(ToLocal(WorldCm.Min), ToLocal(WorldCm.Max)) : FBox(ForceInit);
        }
        FVector UpAt(FVector WorldCm) const { return (WorldCm - CenterCm).GetSafeNormal(); }
        FVector GravityAt(FVector WorldCm) const { return -UpAt(WorldCm); }
        // 将目标径向投到起点切面，返回切向位移（厘米）。背面或平行时无交点。
        TOptional<FVector> TangentDelta(FVector FromCm, FVector TargetCm) const;
    };

    // 编辑器预览和游戏状态创建前，使用与 Entry 相同的坐标约定。
    GALAXYHAVENGAMEPLAY_API FPlanetFrame FrameFor(const UWorld* World);
}
