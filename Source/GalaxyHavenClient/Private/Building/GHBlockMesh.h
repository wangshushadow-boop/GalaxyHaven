#pragma once

#include "Building/GHBlockTypes.h"

namespace GH::Building::Block
{
    // 沿用建筑视图的顶点色、亮度和三角形绕序，预览只绘制材质色样。
    using FDrawQuad = TFunctionRef<void(FVector, FVector, int32, int32, FColor, int32 ChunkIndex)>;
    void DrawMesh(TConstArrayView<uint8> Cells, bool bPreview, FDrawQuad Draw, const TSet<int32>* Mask = nullptr);
}
