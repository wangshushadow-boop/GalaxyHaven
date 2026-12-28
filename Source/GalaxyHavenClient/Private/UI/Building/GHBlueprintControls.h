#pragma once

#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"

namespace GH::Building
{
    inline auto EditorButtons(FMargin Padding)
    {
        return [Padding](const FString& Label, auto Click, FLinearColor Tint = UIStyle::Light, FName Tag = NAME_None)
        {
            return UIStyle::ActionButton(Tag, FText::FromString(Label), MoveTemp(Click), Tint, Padding);
        };
    }
}
