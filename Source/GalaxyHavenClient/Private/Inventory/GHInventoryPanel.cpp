#include "Inventory/GHInventoryPanel.h"
#include "Inventory/SGHFieldPack.h"
#include "Settings/GHPlayerSettings.h"
#include "Galaxy/SGHGalaxyMap.h"
#include "Galaxy/GHChartStyle.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHInventory"

void UGHInventoryPanel::PlayerControllerChanged(APlayerController* NewPlayerController)
{
    RemovePanel();
    UGameViewportClient* Client = GetLocalPlayer()->ViewportClient;
    if (!Client || !NewPlayerController)
    {
        return;
    }
    TWeakObjectPtr<UGHInventoryComponent> Inventory = NewPlayerController->FindComponentByClass<UGHInventoryComponent>();
    if (!Inventory.IsValid())
    {
        return;
    }

    Memory = MakeShared<GH::Pack::FPackMemory>();
    Viewport = Client;
    const auto InventoryView = SNew(SBox);
    const auto Galaxy = SNew(SGHGalaxyMap, NewPlayerController);
    const auto Pages = SNew(SWidgetSwitcher)
        + SWidgetSwitcher::Slot()[Galaxy]
        + SWidgetSwitcher::Slot()[InventoryView];
    const auto ChartPack = SNew(GH::Pack::SFieldPack,Inventory)
        .OnClose_Lambda([Weak = Pages.ToWeakPtr()]
        {
            if (auto Switch = Weak.Pin()) Switch->SetActiveWidgetIndex(0);
            return FReply::Handled();
        });
    // 地表由整个 HUD 应用界面缩放，星图单独对背包应用一次。
    const TWeakObjectPtr<UGHPlayerSettings> Settings = GetLocalPlayer()->GetSubsystem<UGHPlayerSettings>();
    InventoryView->SetContent(SNew(SDPIScaler).DPIScale_Lambda([Settings] {
        return Settings.IsValid() ? float(Settings->Get(GH::Options::EId::Scale)) : 1.f;
    })[ChartPack]);
    const auto Interface = SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor_Lambda([Galaxy]() -> FSlateColor
        {
            return Galaxy->IsVisiting() ? FLinearColor::Transparent : GH::ChartStyle::Ink;
        }).Padding(0)
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SBorder).BorderImage(GH::ChartStyle::Frame()).Padding(24, 13).Visibility_Lambda([Galaxy]
            {
                return Galaxy->IsVisiting() ? EVisibility::Collapsed : EVisibility::Visible;
            })
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                        .ColorAndOpacity(GH::ChartStyle::Cyan).Text(INVTEXT("GALAXY  /  HAVEN"))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(18,0)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",17))
                        .ColorAndOpacity(FLinearColor::White)
                        .Text_Lambda([Pages]
                        {
                            return Pages->GetActiveWidgetIndex() == 0 ? LOCTEXT("Chart", "银河星图") : LOCTEXT("Inventory", "随身背包");
                        })
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Tag(TEXT("ToggleBag")).ButtonStyle(GH::ChartStyle::Button()).TextStyle(GH::ChartStyle::Action()).ContentPadding(FMargin(19, 9))
                    .ButtonColorAndOpacity(GH::ChartStyle::Cyan).ForegroundColor(GH::ChartStyle::Ink)
                    .Text_Lambda([Pages]
                    {
                        return Pages->GetActiveWidgetIndex() == 0 ? LOCTEXT("ShowBag", "打开背包") : LOCTEXT("ShowChart", "返回星图");
                    })
                    .OnClicked_Lambda([Pages,ChartPack]
                    {
                        const bool bOpen = Pages->GetActiveWidgetIndex() == 0;
                        Pages->SetActiveWidgetIndex(bOpen ? 1 : 0);
                        if (bOpen)
                        {
                            ChartPack->Open();
                            return FReply::Handled().SetUserFocus(ChartPack);
                        }
                        return FReply::Handled();
                    })
                ]
            ]
        ]
        + SVerticalBox::Slot().FillHeight(1)[Pages]
    ];
    // 玩家层已经应用引擎的 DPI 曲线。按实际视口修正，给窄窗口留足工具栏空间。
    Panel = SNew(SDPIScaler).DPIScale_Lambda([Weak = Viewport]
    {
        if (!Weak.IsValid() || !Weak->Viewport) return 1.f;
        const FIntPoint Size = Weak->Viewport->GetSizeXY();
        if (Size.X <= 0 || Size.Y <= 0) return 1.f;
        const float Scale = FMath::Min3(Size.X / 960.f, Size.Y / 640.f, .3f + Size.Y * .000875f);
        return Scale / GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Size);
    })[Interface];
    Client->AddViewportWidgetForPlayer(GetLocalPlayer(), Panel.ToSharedRef(), 10);
    NewPlayerController->SetShowMouseCursor(true);
    NewPlayerController->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
}

void UGHInventoryPanel::RemovePanel()
{
    if (Viewport.IsValid() && Panel.IsValid())
    {
        Viewport->RemoveViewportWidgetForPlayer(GetLocalPlayer(), Panel.ToSharedRef());
    }
    Panel.Reset();
    Memory.Reset();
    Viewport.Reset();
}

void UGHInventoryPanel::Deinitialize()
{
    RemovePanel();
    Super::Deinitialize();
}

#undef LOCTEXT_NAMESPACE
