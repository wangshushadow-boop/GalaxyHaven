#pragma once

#include "Planet/GHSurfaceMesh.h"

class UDynamicMeshComponent;
class UMaterialInterface;

namespace GH::Planet
{
    // 粗网格始终使用天然高度。只在所在范围全部有近景时撤下一面。
    class FPlanetShell
    {
    public:
        FPlanetShell(const FHomeTerrain& Field, TSet<FChunkKey> Installed);
        bool IsReady() const { return Initial.IsEmpty(); }
        bool NeedsCover(FChunkKey Key) const;
        void SetCovered(FChunkKey Key, bool bCovered);
        void Flush(AGHHomeScene& Scene, UMaterialInterface* Material);

    private:
        using FMesh = UE::Geometry::FDynamicMesh3;
        FMesh BuildPatch(int32 Index) const;
        TArray<FVector> Points;
        TArray<FVector3f> Normals;
        TArray<FVector4f> Colors;
        TArray<FIntVector> Faces;
        TArray<int32> Missing;
        TMap<FChunkKey, TArray<int32>> FacesByKey;
        TSet<FChunkKey> Covered;
        int32 PatchSize = 0;
        int32 NextDirty = 0;
        TSet<int32> Dirty;
        TArray<FMesh> Initial;
        TArray<TWeakObjectPtr<UDynamicMeshComponent>> Visuals;
    };
}
