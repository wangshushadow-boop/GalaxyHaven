#pragma once

#include "Building/GHBlockTypes.h"

class UWorld;

namespace GH::Building::Block
{
    // 每个已登记的片段必须非空，且内部通过六面相连。
    GALAXYHAVENGAMEPLAY_API bool Valid(TConstArrayView<uint8> Cells);

    // Before 为同地基全部静态积木的有序并集。分片按最小格号升序，空地基没有分片。
    // 材料冲突、非法范围或无变化时返回 false，不改写输出。支撑和扣料由提交方复核。
    GALAXYHAVENGAMEPLAY_API bool PlanEdit(TConstArrayView<uint8> Before, const FStroke& Stroke,
        TArray<FChange>& Changes, TArray<TArray<uint8>>& Components);

    // 以命中格心为球心，返回同地基内的候选格号，按格号升序，含半径边界。
    GALAXYHAVENGAMEPLAY_API bool ShellArea(FIntVector Origin, double RadiusCm, TArray<int32>& Indices);

    // Hits 为本次命中的实心格。Scars 按格号记录剩余耐久，调用方只传入本次暂存副本。
    // 仅产生伤痕时 Changes 和 Components 均为空。拒绝时三个输出保持不变。
    GALAXYHAVENGAMEPLAY_API bool PlanShell(TConstArrayView<uint8> Before, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int32,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World = nullptr);

    // 命中点、命中盒中心及半尺寸均以地基顶面中心为原点，使用 UE 局部厘米。
    // Cells 为被命中的单一片段。失败时不修改 Out。
    GALAXYHAVENGAMEPLAY_API bool PickCell(TConstArrayView<uint8> Cells, FVector Local, FVector LocalNormal,
        FVector BoxCenter, FVector BoxExtent, FIntVector& Out);
}
