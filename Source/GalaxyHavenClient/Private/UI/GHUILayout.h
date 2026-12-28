#pragma once

#include "Widgets/SWidget.h"

namespace GH::UI
{
    inline double FitScale(FVector2D Room, FVector2D Size)
    {
        return FMath::Min(Room.X / FMath::Max(1.,Size.X), Room.Y / FMath::Max(1.,Size.Y));
    }

    // 拖动时鼠标由来源控件捕获。目标折叠后仍可能有旧几何，命中后再检查它的父链。
    inline bool VisibleAt(TSharedPtr<const SWidget> Widget, FVector2D Screen, const SWidget* Root = nullptr)
    {
        if (!Widget || !Widget->GetTickSpaceGeometry().IsUnderLocation(Screen)) return false;
        while (Widget)
        {
            if (!Widget->GetVisibility().IsVisible()) return false;
            if (Widget.Get() == Root) return true;
            Widget = Widget->GetParentWidget();
        }
        return Root == nullptr;
    }
}
