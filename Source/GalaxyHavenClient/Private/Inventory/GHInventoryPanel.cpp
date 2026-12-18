#include "Inventory/GHInventoryPanel.h"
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
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHInventory"

namespace
{
    using namespace GH::ChartStyle;

    TSharedRef<SWidget> TransferButton(TWeakObjectPtr<UGHInventoryComponent> Inventory, uint8 Item, bool bStore)
    {
        return SNew(SButton).Tag(FName(*FString::Printf(TEXT("%s%d"), bStore ? TEXT("Store") : TEXT("Take"), Item)))
            .ButtonStyle(Button()).TextStyle(Action()).HAlign(HAlign_Center).ContentPadding(FMargin(8,8)).IsFocusable(false)
            .ButtonColorAndOpacity(bStore ? Cyan : Gold).ForegroundColor(Ink)
            .IsEnabled_Lambda([=]
            {
                return Inventory.IsValid() && !Inventory->IsPending() && Inventory->PreviewTransfer(Item, bStore) > 0;
            })
            .Text_Lambda([=]
            {
                const int32 Amount = Inventory.IsValid() ? Inventory->PreviewTransfer(Item, bStore) : 0;
                return FText::Format(bStore ? LOCTEXT("Store", "存入 {0}") : LOCTEXT("Take", "取出 {0}"), Amount);
            })
            .OnClicked_Lambda([=]
            {
                if (Inventory.IsValid()) Inventory->RequestTransfer(Item, bStore);
                return FReply::Handled();
            });
    }

    TSharedRef<SWidget> Quantity(TWeakObjectPtr<UGHInventoryComponent> Inventory, uint8 Item, bool bBag)
    {
        static const FProgressBarStyle Gauge = FProgressBarStyle()
            .SetBackgroundImage(FSlateRoundedBoxBrush(FLinearColor(FColor(40,61,74)), 1.f))
            .SetFillImage(FSlateRoundedBoxBrush(FLinearColor::White, 1.f));
        const int32 Limit = GH::Inventory::Resources[Item].Capacity;
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
                .Text_Lambda([=]
                {
                    if (!Inventory.IsValid() || !Inventory->GetSnapshot().Revision) return INVTEXT("—");
                    return FText::FromString(FString::Printf(TEXT("%d  /  %d"), Inventory->GetSnapshot().Quantity(Item, bBag), Limit));
                })
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,5,0,0)
            [
                SNew(SBox).HeightOverride(4)
                [
                    SNew(SProgressBar).Style(&Gauge).FillColorAndOpacity(bBag ? Cyan : Gold)
                    .Percent_Lambda([=]() -> TOptional<float>
                    {
                        return Inventory.IsValid() ? float(Inventory->GetSnapshot().Quantity(Item, bBag)) / Limit : 0.f;
                    })
                ]
            ];
    }
}

TSharedRef<SWidget> UGHInventoryPanel::MakeInventory(TWeakObjectPtr<UGHInventoryComponent> Inventory)
{
    using namespace GH::ChartStyle;
    auto Rows = SNew(SVerticalBox);
    for (uint8 Item = 0; Item < GH::Inventory::ResourceCount; ++Item)
    {
        Rows->AddSlot().AutoHeight().Padding(0,2)
        [
            SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Ink).Padding(14,10)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(.75f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",15))
                    .Text(FText::FromString(GH::Inventory::Resources[Item].Name))
                ]
                + SHorizontalBox::Slot().FillWidth(1.3f).VAlign(VAlign_Center).Padding(0,0,24,0)[Quantity(Inventory,Item,true)]
                + SHorizontalBox::Slot().FillWidth(.8f).Padding(0,0,4,0)[TransferButton(Inventory,Item,true)]
                + SHorizontalBox::Slot().FillWidth(.8f).Padding(4,0,0,0)[TransferButton(Inventory,Item,false)]
                + SHorizontalBox::Slot().FillWidth(1.3f).VAlign(VAlign_Center).Padding(24,0,0,0)[Quantity(Inventory,Item,false)]
            ]
        ];
    }
    return SNew(SBox).WidthOverride(700)
    [
        SNew(SBorder).Padding(24).BorderImage(Frame())
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(STextBlock).Text(LOCTEXT("Title", "材料库存")).ColorAndOpacity(Light)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 20))
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(14,18,14,6)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(.75f)[SNew(STextBlock).Text(INVTEXT("材料")).ColorAndOpacity(Muted)]
                + SHorizontalBox::Slot().FillWidth(1.3f)[SNew(STextBlock).Text(INVTEXT("随身背包")).ColorAndOpacity(Cyan)]
                + SHorizontalBox::Slot().FillWidth(1.6f).HAlign(HAlign_Center)[SNew(STextBlock).Text(INVTEXT("转移数量")).ColorAndOpacity(Muted)]
                + SHorizontalBox::Slot().FillWidth(1.3f).Padding(24,0,0,0)[SNew(STextBlock).Text(INVTEXT("私人箱子")).ColorAndOpacity(Gold)]
            ]
            + SVerticalBox::Slot().AutoHeight()[Rows]
            + SVerticalBox::Slot().AutoHeight().Padding(0,14,0,0)
            [
                SNew(STextBlock).ColorAndOpacity(Muted).Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
                .Text_Lambda([Inventory]
                {
                    if (!Inventory.IsValid() || !Inventory->GetSnapshot().Revision || Inventory->IsPending())
                        return LOCTEXT("Sync", "正在同步库存…");
                    const auto Last = Inventory->GetTransferFeedback();
                    return Last.IsEmpty() ? LOCTEXT("Hint","采集所得进入背包。填充优先使用背包中的泥土，再使用石材。") : Last;
                })
            ]
        ]
    ];
}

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

    Viewport = Client;
    const auto InventoryView = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[MakeInventory(Inventory)];
    const auto Galaxy = SNew(SGHGalaxyMap, NewPlayerController);
    const auto Pages = SNew(SWidgetSwitcher)
        + SWidgetSwitcher::Slot()[Galaxy]
        + SWidgetSwitcher::Slot()[InventoryView];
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
                            return Pages->GetActiveWidgetIndex() == 0 ? LOCTEXT("Chart", "银河星图") : LOCTEXT("Inventory", "背包与私人箱子");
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
                    .OnClicked_Lambda([Pages]
                    {
                        Pages->SetActiveWidgetIndex(1 - Pages->GetActiveWidgetIndex());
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
    Viewport.Reset();
}

void UGHInventoryPanel::Deinitialize()
{
    RemovePanel();
    Super::Deinitialize();
}

#undef LOCTEXT_NAMESPACE
