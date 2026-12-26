#include "Building/SGHBuildTile.h"

#include "Galaxy/GHChartStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    void SBuildTile::Construct(const FArguments& Args)
    {
        static const FLinearColor Accent(FColor(101,239,212));
        static const FButtonStyle Idle = FButtonStyle()
            .SetNormal(FSlateRoundedBoxBrush(FLinearColor(FColor(27,46,65,208)),9.f))
            .SetHovered(FSlateRoundedBoxBrush(FLinearColor(FColor(42,67,87)),9.f,Accent.CopyWithNewOpacity(.5f),1.f))
            .SetPressed(FSlateRoundedBoxBrush(FLinearColor(FColor(32,76,88)),9.f,Accent,1.f));
        static const FButtonStyle Active = FButtonStyle(Idle)
            .SetNormal(FSlateRoundedBoxBrush(FLinearColor(FColor(39,78,89)),9.f,Accent,1.5f))
            .SetHovered(FSlateRoundedBoxBrush(FLinearColor(FColor(48,92,102)),9.f,Accent,1.5f));

        Pick = Args._OnPress;
        RightClick = Args._OnRightClick;
        const auto Body = SNew(SOverlay).Visibility(EVisibility::HitTestInvisible)
            + SOverlay::Slot()
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                [ Args._Icon.Widget ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,2,0,0)
                [
                    SNew(STextBlock).Text(Args._Label).Justification(ETextJustify::Center)
                    .Font(FCoreStyle::GetDefaultFontStyle(Args._Selected ? "Bold" : "Regular",10))
                    .ColorAndOpacity(Args._Selected ? Accent : ChartStyle::Light)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                ]
            ];
        if (Args._Selected)
            Body->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top)
            [ SNew(SImage).Image(FCoreStyle::Get().GetBrush("Icons.Check")).ColorAndOpacity(Accent) ];

        SButton::Construct(SButton::FArguments().ButtonStyle(Args._Selected ? &Active : &Idle)
            .IsFocusable(false).ContentPadding(4).OnClicked(Args._OnClicked)[Body]);
        SetCanTick(false);
        SetCursor(EMouseCursor::Hand);
        if (Args._Detail.Widget != SNullWidget::NullWidget)
        {
            // 游戏视口的 STooltipPresenter 按鼠标偏移 12 定位，并在视口边缘自动避让。
            static const FSlateRoundedBoxBrush Glass(FLinearColor(FColor(9,27,43,218)),12.f,
                Accent.CopyWithNewOpacity(.36f),1.f);
            SetToolTip(SNew(SToolTip).Visibility(EVisibility::HitTestInvisible)
                .BorderImage(&Glass).TextMargin(FMargin(12,10))[Args._Detail.Widget]);
        }
    }

    FReply SBuildTile::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Mouse)
    {
        if (!IsEnabled()) return FReply::Unhandled();
        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton && RightClick.IsBound())
            return RightClick.Execute();
        // 快捷栏拖放由建造面板统一捕获鼠标，普通按钮沿用 SButton 的松开点击。
        if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton && Pick.IsBound())
            return Pick.Execute(Mouse);
        return SButton::OnMouseButtonDown(Geometry,Mouse);
    }
}
