#include "Inventory/GHInventoryPanel.h"
#include "Galaxy/SGHGalaxyMap.h"
#include "Galaxy/GHChartStyle.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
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
    const FLinearColor Mint(0.21f, 0.84f, 0.67f);
    const FLinearColor Amber(1.0f, 0.64f, 0.22f);

    TSharedRef<SWidget> MakeSlot(TWeakObjectPtr<UGHInventoryComponent> Inventory, bool bBag)
    {
        const FLinearColor Accent = bBag ? Mint : Amber;
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(STextBlock)
                .Text(bBag ? LOCTEXT("Bag", "随身背包") : LOCTEXT("Chest", "私人箱子"))
                .ColorAndOpacity(Accent)
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 6)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
                .Text_Lambda([Inventory, bBag]
                {
                    if (!Inventory.IsValid() || !Inventory->GetSnapshot().Revision)
                    {
                        return LOCTEXT("Waiting", "—");
                    }
                    const auto& State = Inventory->GetSnapshot();
                    return FText::Format(LOCTEXT("Count", "{0} / {1}"),
                        bBag ? State.Bag : State.Chest, Inventory->GetCapacity());
                })
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox).HeightOverride(6)
                [
                    SNew(SProgressBar).FillColorAndOpacity(Accent)
                    .Percent_Lambda([Inventory, bBag]() -> TOptional<float>
                    {
                        if (!Inventory.IsValid())
                        {
                            return 0.f;
                        }
                        const auto& State = Inventory->GetSnapshot();
                        return float(bBag ? State.Bag : State.Chest) / Inventory->GetCapacity();
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 18, 0, 0)
            [
                SNew(SButton).ButtonStyle(GH::ChartStyle::Button()).HAlign(HAlign_Center).ContentPadding(FMargin(10, 9))
                .ForegroundColor(FLinearColor::Black)
                .ButtonColorAndOpacity(Accent)
                .IsEnabled_Lambda([Inventory, bBag]
                {
                    return Inventory.IsValid() && !Inventory->IsPending() &&
                        Inventory->PreviewTransfer(bBag) > 0;
                })
                .Text_Lambda([Inventory, bBag]
                {
                    const int32 Amount = Inventory.IsValid() ? Inventory->PreviewTransfer(bBag) : 0;
                    return FText::Format(bBag ? LOCTEXT("Store", "存入 {0} 份") : LOCTEXT("Take", "取出 {0} 份"), Amount);
                })
                .OnClicked_Lambda([Inventory, bBag]
                {
                    if (Inventory.IsValid())
                    {
                        Inventory->RequestTransfer(bBag);
                    }
                    return FReply::Handled();
                })
            ];
    }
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
    const auto InventoryView = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(480)
        [
            SNew(SBorder).Padding(28)
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(0.016f, 0.033f, 0.06f, 0.98f))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock).Text(LOCTEXT("Title", "木材转移"))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 22)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().Padding(0, 0, 12, 0)[MakeSlot(Inventory, true)]
                    + SHorizontalBox::Slot().Padding(12, 0, 0, 0)[MakeSlot(Inventory, false)]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock).ColorAndOpacity(FLinearColor(0.64f, 0.75f, 0.88f))
                    .Text_Lambda([Inventory]
                    {
                        if (!Inventory.IsValid() || !Inventory->GetSnapshot().Revision || Inventory->IsPending())
                        {
                            return LOCTEXT("Sync", "正在同步库存…");
                        }
                        const int32 Moved = Inventory->GetLastMoved();
                        if (Moved < 0)
                        {
                            return FText::Format(LOCTEXT("Hint", "每次最多转移 {0} 份，按钮显示可转数量。"), Inventory->GetBatchSize());
                        }
                        return Moved == 0 ? LOCTEXT("Rejected", "库存已变化，请按最新数量重试。")
                                          : FText::Format(LOCTEXT("Done", "已转移 {0} 份木材。"), Moved);
                    })
                ]
            ]
        ]
    ];
    const auto Pages = SNew(SWidgetSwitcher)
        + SWidgetSwitcher::Slot()[SNew(SGHGalaxyMap, NewPlayerController)]
        + SWidgetSwitcher::Slot()[InventoryView];
    Panel = SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(FColor(5, 12, 26))).Padding(0)
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(20, 12)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().VAlign(VAlign_Center)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 17))
                .ColorAndOpacity(FLinearColor::White)
                .Text_Lambda([Pages]
                {
                    return Pages->GetActiveWidgetIndex() == 0 ? LOCTEXT("Chart", "银河星图") : LOCTEXT("Inventory", "背包与私人箱子");
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).ButtonStyle(GH::ChartStyle::Button()).ContentPadding(FMargin(19, 9))
                .ButtonColorAndOpacity(Mint).ForegroundColor(FLinearColor(FColor(8, 21, 36)))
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
        + SVerticalBox::Slot().FillHeight(1)[Pages]
    ];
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
