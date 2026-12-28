#pragma once

#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"

namespace GH::Building
{
    inline auto EditorButtons(FMargin Padding)
    {
        return [Padding](const FString& Label, auto Click, FLinearColor Tint = UIStyle::Light, FName Tag = NAME_None)
        {
            return SNew(SButton).Tag(Tag).IsFocusable(false).ButtonStyle(UIStyle::Button()).TextStyle(UIStyle::Action())
                .ContentPadding(Padding).ButtonColorAndOpacity(Tint).ForegroundColor(UIStyle::Ink)
                .Text(FText::FromString(Label)).OnClicked_Lambda(MoveTemp(Click));
        };
    }
}
