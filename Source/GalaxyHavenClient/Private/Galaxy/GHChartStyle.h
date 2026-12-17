#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/SlateTypes.h"

namespace GH::ChartStyle
{
    inline const FButtonStyle* Button()
    {
        static const FButtonStyle Style = FButtonStyle()
            .SetNormal(FSlateRoundedBoxBrush(FLinearColor(.76f, .83f, .92f), 6.f))
            .SetHovered(FSlateRoundedBoxBrush(FLinearColor::White, 6.f))
            .SetPressed(FSlateRoundedBoxBrush(FLinearColor(.52f, .62f, .8f), 6.f));
        return &Style;
    }
}
