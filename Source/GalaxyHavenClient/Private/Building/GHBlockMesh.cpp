#include "Building/GHBlockMesh.h"
#include "Building/GHBlockGeometry.h"

namespace GH::Building::Block
{
    void DrawMesh(TConstArrayView<uint8> Cells, bool bPreview, FDrawQuad Draw, const TSet<int32>* Mask)
    {
        VisitFaces(Cells, [&](const Wall::FBoxPart& Bounds, int32 Axis, int32 Sign, uint8 Material, int32 ChunkIndex)
        {
            const FColor Tint = Material == Wood ? FColor(197,132,75) :
                Material == Iron ? FColor(94,143,179) :
                Material == Copper ? FColor(216,104,61) : FColor(153,173,193);
            FVector Half = Bounds.Extent;
            if (bPreview)
            {
                // 小块色样浮在轮廓内，换料时也能看到所选材质，不盖住命中点周围的结构。
                Half = Half.ComponentMin(FVector(3.));
                Half[Axis] = Bounds.Extent[Axis] + .1;
            }
            Draw(Bounds.Center, Half, Axis, Sign, Tint, ChunkIndex);
        }, Mask);
    }
}
