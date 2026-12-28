#include "UI/SGHRootLayout.h"
#include "UI/Galaxy/SGHGalaxyMap.h"
#include "UI/GHUIStyle.h"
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
    const TWeakObjectPtr<UGHPlayerSettings> Settings = Controller->GetLocalPlayer()->GetSubsystem<UGHPlayerSettings>();
    // 地表对整个 HUD 应用玩家缩放，星图只对背包应用一次。
    Pages = SNew(SWidgetSwitcher)
        + SWidgetSwitcher::Slot()
        [
            SNew(SGHGalaxyMap, Controller).OnVisit(this, &SGHRootLayout::VisitPlanet)
        ]
        + SWidgetSwitcher::Slot()
        [
            SNew(SDPIScaler).DPIScale_Lambda([Settings] {
                return Settings.IsValid() ? float(Settings->Get(GH::Options::EId::Scale)) : 1.f;
            })
            [
                SAssignNew(ChartPack, GH::Pack::SFieldPack, Inventory, Memory, Settings.Get()).OnClose(this, &SGHRootLayout::ShowChart)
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
                SNew(SBorder).BorderImage(Frame()).Padding(24, 13).Visibility_Lambda([this]
                {
                    return Pages->GetActiveWidgetIndex() == PlanetPage ? EVisibility::Collapsed : EVisibility::Visible;
                })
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

FReply SGHRootLayout::ToggleChartBag()
{
    if (Pages->GetActiveWidgetIndex() == BagPage)
    {
        ChartPack->ResetDrag();
        return ShowChart();
    }
    Pages->SetActiveWidgetIndex(BagPage);
    ChartPack->Open();
    return FReply::Handled().SetUserFocus(ChartPack.ToSharedRef());
}

FReply SGHRootLayout::ShowChart()
{
    Pages->SetActiveWidgetIndex(ChartPage);
    return FReply::Handled().SetUserFocus(BagButton.ToSharedRef());
}

void SGHRootLayout::VisitPlanet(const FGHChartPlanet& Home, bool bLand)
{
    if (!Player.IsValid() || Pages->GetActiveWidgetIndex() != ChartPage) return;
    PlanetSlot->SetContent(SNew(SGHPlanetView, Player.Get(), Home, Memory, Hotbar)
        .AutoLand(bLand).OnReturn(this, &SGHRootLayout::LeavePlanet));
    Pages->SetActiveWidgetIndex(PlanetPage);
}

void SGHRootLayout::LeavePlanet()
{
    Pages->SetActiveWidgetIndex(ChartPage);
    PlanetSlot->SetContent(SNullWidget::NullWidget);
}

#undef LOCTEXT_NAMESPACE
