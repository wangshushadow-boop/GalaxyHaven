#pragma once

#include "DynamicMesh/DynamicMesh3.h"
#include "Planet/GHHomeTerrain.h"
struct FKAggregateGeom;
class UDynamicMeshComponent;

namespace GH::Planet
{
    // 后台只构造普通网格数据，组件和材质留在游戏线程创建。
    struct FChunkMesh
    {
        FIntVector Key;
        UE::Geometry::FDynamicMesh3 Mesh;
    };
    TArray<FChunkMesh> BuildChunks(const FHomeTerrain& Terrain, const TArray<FIntVector>& Keys);
    UDynamicMeshComponent* NewHomeSurface(AActor& Owner);
    void BuildRock(const FFallenRock& Rock, UE::Geometry::FDynamicMesh3& Mesh, FKAggregateGeom& Collision);
}
