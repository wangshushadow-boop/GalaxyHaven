#pragma once

#include "Async/Future.h"
#include "Planet/GHSurfaceMesh.h"

class AGHHomeScene;
class UDynamicMeshComponent;
class UMaterialInterface;

namespace GH::Planet
{
    // 全景镜头只补显示网格。角色已经安装的地形始终优先，包括确认无表面的块。
    struct FOrbitDetail
    {
        TSet<FChunkKey> Covered;
        TArray<FChunkKey> Changed;
        TMap<FChunkKey, TWeakObjectPtr<UDynamicMeshComponent>> Retired;
        void Update(AGHHomeScene& Scene, const FHomeTerrain& Field, UMaterialInterface* Material,
            const TSet<FChunkKey>& Installed, const TOptional<FVector>& EyeCm);
        void Invalidate(TConstArrayView<FChunkKey> Keys);
        void Discard(FChunkKey Key);

    private:
        void Focus(const FHomeTerrain& Field, const TOptional<FVector>& EyeCm);
        bool Install(AGHHomeScene& Scene, UMaterialInterface* Material, FChunkMesh&& Chunk);
        TOptional<FVector> CenterM;
        TArray<FChunkKey> Wanted;
        TMap<FChunkKey, TWeakObjectPtr<UDynamicMeshComponent>> Visuals;
        TSharedPtr<const FHomeTerrain> Snapshot;
        TOptional<FChunkKey> Request;
        TFuture<FChunkMesh> Work;
    };
}
