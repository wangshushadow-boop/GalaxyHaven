#pragma once

#include "CoreMinimal.h"

namespace GH::Planet
{
    // 编号沿用球网顶点号。脚点为星心局部米坐标，弧长按基准球计算。
    struct FSurfaceSite
    {
        int32 Id;
        FVector FootM;
        double PlateauArcM;
        double ApproachArcM; // 台地至山口的主路，缺失时为正无穷。
        FVector ApproachUp = FVector::ZeroVector; // 主路上最近点的单位方向
        double AreaM2 = 0.; // 扰动前球网顶点分摊的基准球面积。
    };

    struct FSiteWeight
    {
        int32 Id;
        uint32 Ticket;
        double Weight;
    };

    GALAXYHAVENGAMEPLAY_API uint32 SiteTicket(uint32 Seed, FAnsiStringView Purpose, TConstArrayView<uint32> Keys = {});
    // 返回正权样本的编号，允许稀疏编号。非法输入返回空值。
    GALAXYHAVENGAMEPLAY_API TOptional<TArray<int32>> RankSites(TConstArrayView<FSiteWeight> Sites);
    GALAXYHAVENGAMEPLAY_API TOptional<bool> MeetsSpacing(FVector Up, TConstArrayView<FVector> OccupiedUp,
        double RadiusM, double GapM);
}
