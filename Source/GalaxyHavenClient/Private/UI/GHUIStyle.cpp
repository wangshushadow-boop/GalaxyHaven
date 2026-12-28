#include "UI/GHUIStyle.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::UIStyle
{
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
}
