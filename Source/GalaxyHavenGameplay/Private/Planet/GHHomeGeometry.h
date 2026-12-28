#pragma once

#include "Planet/GHSurfaceMesh.h"
struct FKAggregateGeom;
class UDynamicMeshComponent;

namespace GH::Planet
{
    // 同批共享只读地形。每个键只构建一次，按 X/Y/Z 返回，和调度顺序无关。
    TArray<FChunkMesh> BuildChunks(const FHomeTerrain& Terrain, TArray<FChunkKey> Keys,
        const TMap<FIntVector, float>* Pending = nullptr);
    bool ChunksComplete(TConstArrayView<FChunkMesh> Built);
    UDynamicMeshComponent* NewHomeSurface(AActor& Owner);
    void BuildRock(const FFallenRock& Rock, UE::Geometry::FDynamicMesh3& Mesh, FKAggregateGeom& Collision);
}
