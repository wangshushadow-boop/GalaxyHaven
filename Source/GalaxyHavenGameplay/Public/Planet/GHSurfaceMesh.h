#pragma once

#include "DynamicMesh/DynamicMesh3.h"
#include "Planet/GHHomeTerrain.h"

namespace GH::Planet
{
    // 只生成数据。物理现场和本地观察视图可分别消费同一套格点和网格。
    enum class EChunkResult : uint8 { Failed, Empty, Surface };
    struct FChunkMesh
    {
        FChunkKey Key;
        EChunkResult Result = EChunkResult::Failed;
        uint32 SurfaceHash = 0;
        uint32 NaturalHash = 0;
        UE::Geometry::FDynamicMesh3 Mesh;
    };

    GALAXYHAVENGAMEPLAY_API FChunkMesh BuildChunk(const FHomeTerrain& Terrain, FChunkKey Key,
        const TMap<FIntVector, float>* Pending = nullptr);
    // 星心局部米坐标。只返回由近到远的键，不加入场景的物理需求。
    GALAXYHAVENGAMEPLAY_API TArray<FChunkKey> ViewChunks(FVector CenterM, double RadiusM);
}
