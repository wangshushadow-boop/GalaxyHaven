#include "UI/SGHRootLayout.h"
#include "UI/Galaxy/SGHGalaxyMap.h"
#include "UI/GHUIStyle.h"
#include "UI/GHUIFocus.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Settings/GHPlayerSettings.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHInventory"

void SGHRootLayout::Construct(const FArguments&, APlayerController* Controller, UGHInventoryComponent* Inventory)
{
    using namespace GH::UIStyle;
    Player = Controller;
    Settings = Controller->GetLocalPlayer()->GetSubsystem<UGHPlayerSettings>();
    // 地表对整个 HUD 应用玩家缩放，星图只对背包应用一次。
    Pages = SNew(SWidgetSwitcher)
        + SWidgetSwitcher::Slot()
        [
            SAssignNew(Chart, SGHGalaxyMap, Controller).OnVisit(this, &SGHRootLayout::VisitPlanet)
        ]
        + SWidgetSwitcher::Slot()
        [
            SNew(SDPIScaler).DPIScale_Lambda([this] {
                return Settings.IsValid() ? float(Settings->Get(GH::Options::EId::Scale)) : 1.f;
            })
            [
                SAssignNew(ChartPack, GH::Pack::SFieldPack, Inventory, Memory, Settings.Get()).OnClose(this, &SGHRootLayout::ToggleChartBag)
            ]
        ]
        + SWidgetSwitcher::Slot()[SAssignNew(PlanetSlot, SBox)];

    ChildSlot
    [
        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).Padding(0)
        .BorderBackgroundColor_Lambda([this]() -> FSlateColor
        {
            return Pages->GetActiveWidgetIndex() == PlanetPage ? FLinearColor::Transparent : GH::UIStyle::Ink;
        })
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SAssignNew(Header, SBorder).BorderImage(Frame()).Padding(24, 13)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().VAlign(VAlign_Center)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [
                            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                            .ColorAndOpacity(Cyan).Text(INVTEXT("GALAXY  /  HAVEN"))
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(18,0)
                        [
                            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",17))
                            .ColorAndOpacity(FLinearColor::White)
                            .Text_Lambda([this]
                            {
                                return Pages->GetActiveWidgetIndex() == ChartPage ? LOCTEXT("Chart", "银河星图") : LOCTEXT("Inventory", "随身背包");
                            })
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SAssignNew(BagButton, SButton).Tag(TEXT("ToggleBag")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(19, 9))
                        .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                        .Text_Lambda([this]
                        {
                            return Pages->GetActiveWidgetIndex() == ChartPage ? LOCTEXT("ShowBag", "打开背包") : LOCTEXT("ShowChart", "返回星图");
                        })
                        .OnClicked(this, &SGHRootLayout::ToggleChartBag)
                    ]
                ]
            ]
            + SVerticalBox::Slot().FillHeight(1)[Pages.ToSharedRef()]
        ]
    ];
}

TSharedRef<SWidget> SGHRootLayout::ChartFocus() const
{
    return BagButton.ToSharedRef();
}

void SGHRootLayout::OnFocusChanging(const FWeakWidgetPath& Previous, const FWidgetPath& Next, const FFocusEvent& Event)
{
    SCompoundWidget::OnFocusChanging(Previous, Next, Event);
    // 窗口停用时 Slate 会归还指针。同一窗口内焦点离开玩家界面时也要结束子控件的捕获。
    if (!Previous.ContainsWidget(this) || Next.ContainsWidget(this)) return;
    auto* Local = Player.IsValid() ? Player->GetLocalPlayer() : nullptr;
    const auto User = Local ? Local->GetSlateUser() : nullptr;
    if (User && uint32(User->GetUserIndex()) == Event.GetUser() && User->GetWeakCursorCapturePath().ContainsWidget(this))
        GH::UI::ApplyReply(Player.Get(), AsShared(), FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock());
}

FReply SGHRootLayout::OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    return RouteChartKey(Event.GetKey(), Event);
}

FReply SGHRootLayout::OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent& Event)
{
    const auto Button = Event.GetEffectingButton();
    return GH::UI::IsPanelClick(Button) ? FReply::Unhandled() : RouteChartKey(Button, Event);
}

FReply SGHRootLayout::OnMouseWheel(const FGeometry&, const FPointerEvent& Event)
{
    if (Event.GetWheelDelta() == 0) return FReply::Unhandled();
    return RouteChartKey(Event.GetWheelDelta() > 0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown, Event);
}

FReply SGHRootLayout::RouteChartKey(FKey Physical, const FInputEvent& Event)
{
    if (Pages->GetActiveWidgetIndex() == PlanetPage || !Settings.IsValid()) return FReply::Unhandled();
    const auto Key = Settings->Resolve(Physical, Event.GetModifierKeys());
    if (Key == EKeys::Escape && Pages->GetActiveWidgetIndex() == BagPage)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        if (ChartPack->DismissSplit()) return GH::UI::FocusPanel(ChartPack.ToSharedRef());
        return ToggleChartBag();
    }
    if (Key != EKeys::Tab) return FReply::Unhandled();
    return Event.IsRepeat() ? FReply::Handled() : ToggleChartBag();
}

FReply SGHRootLayout::ToggleChartBag()
{
    if (Pages->GetActiveWidgetIndex() == PlanetPage) return FReply::Handled();
    if (Pages->GetActiveWidgetIndex() == BagPage)
    {
        if (ChartPack->DragState().Pressed())
        {
            ChartPack->ResetDrag();
            return GH::UI::FocusPanel(ChartPack.ToSharedRef());
        }
        return ShowChart();
    }
    Pages->SetActiveWidgetIndex(BagPage);
    ChartPack->Open();
    return GH::UI::FocusPanel(ChartPack.ToSharedRef());
}

FReply SGHRootLayout::ShowChart(bool bSelectHome)
{
    const int32 Previous = Pages->GetActiveWidgetIndex();
    if (Previous == BagPage) ChartPack->ResetDrag();
    Pages->SetActiveWidgetIndex(ChartPage);
    if (bSelectHome) Chart->SelectResidence();
    if (Previous == PlanetPage) PlanetSlot->SetContent(SNullWidget::NullWidget);
    // Slate 在处理本次回复时就要能找到焦点目标。
    Header->SetVisibility(EVisibility::Visible);
    return GH::UI::FocusPanel(ChartFocus());
}

void SGHRootLayout::VisitPlanet(const FGHChartPlanet& Home, bool bLand)
{
    if (!Player.IsValid() || Pages->GetActiveWidgetIndex() != ChartPage) return;
    const auto Surface = SNew(SGHPlanetView, Player.Get(), Home, Memory, Hotbar)
        .AutoLand(bLand).OnReturn(this, &SGHRootLayout::ShowChart);
    PlanetSlot->SetContent(Surface);
    Header->SetVisibility(EVisibility::Collapsed);
    Pages->SetActiveWidgetIndex(PlanetPage);
    GH::UI::ApplyReply(Player.Get(), AsShared(), GH::UI::FocusPanel(Surface));
}

#undef LOCTEXT_NAMESPACE
