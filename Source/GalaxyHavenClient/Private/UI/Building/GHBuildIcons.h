#pragma once

#include "CoreMinimal.h"

class SWidget;

namespace GH::Building
{
    struct FBlueprintDesign;

    namespace BuildIcons
    {
        // 可选的悬停大图和卡片共用纹理，各自拥有独立的 Slate 控件。
        TSharedRef<SWidget> Design(const FBlueprintDesign& Blueprint, float Width, float Height,
            TSharedPtr<SWidget>* Hover = nullptr);
        TSharedRef<SWidget> Material(int32 Index, float Size);
    }
}
