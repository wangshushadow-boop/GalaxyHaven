#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Input/Reply.h"
#include "Misc/Attribute.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"

class SButton;
class STextBlock;
class SWidget;

namespace GH::UIStyle
{
    inline const FLinearColor Cyan = FColor(78, 244, 233);
    inline const FLinearColor Gold = FColor(255, 190, 86);
    inline const FLinearColor Alert = FColor(255, 106, 94);
    inline const FLinearColor Ink = FColor(5, 15, 24);
    inline const FLinearColor Panel = FColor(10, 26, 41, 239);
    inline const FLinearColor Muted = FColor(161, 193, 210);
    inline const FLinearColor Light = FColor(230, 247, 255);

    TSharedRef<SWidget> Divider(FLinearColor Tint = Cyan.CopyWithNewOpacity(.55f));
    TSharedRef<STextBlock> MakeCaption(const FText& Text, int32 Size = 12, FLinearColor Tint = Light, bool bBold = true);

    TSharedRef<SWidget> Paragraph(const FString& Text, FLinearColor Tint = Light, int32 Size = 12, bool bBold = false);

    TSharedRef<SButton> ActionButton(FName Tag, TAttribute<FText> Text, TFunction<FReply()> Click,
        TOptional<FLinearColor> Accent = {}, FMargin Padding = FMargin(13,7));

    inline const FSlateBrush* Frame()
    {
        static const FSlateRoundedBoxBrush Brush(Panel, 3.f, Cyan.CopyWithNewOpacity(.34f), 1.f);
        return &Brush;
    }

    inline const FTextBlockStyle* Action()
    {
        static const FTextBlockStyle Text = FTextBlockStyle()
            .SetFont(FCoreStyle::GetDefaultFontStyle("Bold", 12))
            .SetColorAndOpacity(FSlateColor::UseForeground());
        return &Text;
    }

    inline const FButtonStyle* Button()
    {
        static const FButtonStyle Style = FButtonStyle()
            .SetNormal(FSlateRoundedBoxBrush(FLinearColor(.91f, .96f, 1.f), 2.f, Cyan.CopyWithNewOpacity(.28f), 1.f))
            .SetHovered(FSlateRoundedBoxBrush(FLinearColor::White, 2.f, Cyan, 2.f))
            .SetPressed(FSlateRoundedBoxBrush(FLinearColor(.58f, .76f, .85f), 2.f, Light, 1.f))
            .SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0,1,0,0));
        return &Style;
    }
}
