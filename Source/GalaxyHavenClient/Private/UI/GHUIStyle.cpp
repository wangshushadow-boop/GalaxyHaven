#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::UIStyle
{
    TSharedRef<SButton> ActionButton(FName Tag, TAttribute<FText> Text, TFunction<FReply()> Click,
        TOptional<FLinearColor> Accent, FMargin Padding)
    {
        return SNew(SButton).Tag(Tag).ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
            .HAlign(HAlign_Center).VAlign(VAlign_Center).ContentPadding(Padding).Cursor(EMouseCursor::Hand)
            .ButtonColorAndOpacity(Accent.Get(Panel)).ForegroundColor(Accent ? Ink : Light)
            .Text(Text).OnClicked_Lambda(MoveTemp(Click));
    }

    TSharedRef<SWidget> Divider(FLinearColor Tint)
    {
        return SNew(SSeparator).Thickness(1.f).SeparatorImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .ColorAndOpacity(Tint).Visibility(EVisibility::HitTestInvisible);
    }

    TSharedRef<STextBlock> MakeCaption(const FText& Text, int32 Size, FLinearColor Tint, bool bBold)
    {
        return SNew(STextBlock).Text(Text).ColorAndOpacity(Tint)
            .Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size));
    }

    TSharedRef<SWidget> Paragraph(const FString& Text, FLinearColor Tint, int32 Size, bool bBold)
    {
        const auto Label = MakeCaption(FText::FromString(Text), Size, Tint, bBold);
        Label->SetAutoWrapText(true);
        return Label;
    }
}
