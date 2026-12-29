#include "UI/Journey/GHCampWidgets.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHStock.h"
#include "Players/GHInventoryReservations.h"
#include "Building/GHPartShape.h"

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    TSharedRef<SWidget> StockBench(TWeakObjectPtr<UGHJourney> Journal, TWeakObjectPtr<UGHInventoryComponent> Bag)
    {
        struct FInputs
        {
            uint8 Material;
            EGHShape Shape;
            int32 Count, Inventory, Layout, JournalRevision, Catalog;
            TWeakObjectPtr<APawn> Pawn;
            bool operator==(const FInputs&) const = default;
        };
        struct FSelection
        {
            uint8 Material = 1;
            EGHShape Shape = EGHShape::Cube;
            int32 Count = 1;
            FInputs Last{};
            Stock::FCraftQuote Cached;
        };
        const auto Pick = MakeShared<FSelection>();
        // 按钮、费用文本和最大数量共用报价。选择、换角、配方或库存预留改变时立即重算。
        const auto Quote = [Journal,Bag,Pick]{
            if (!Bag.IsValid() || !Journal.IsValid()) return Stock::FCraftQuote{};
            const auto& State = Journal->State();
            const auto& Snapshot = Bag->GetSnapshot();
            const auto* Player = Cast<APlayerController>(Bag->GetOwner());
            const FInputs Inputs{Pick->Material, Pick->Shape, Pick->Count, Snapshot.Revision, Snapshot.Layout.Version,
                State.Revision, Pack::ItemCatalogVersion(), Player ? Player->GetPawn() : nullptr};
            if (Inputs != Pick->Last)
            {
                Pick->Last = Inputs;
                Pick->Cached = Snapshot.QuoteStockCraft(Pick->Material, Pick->Shape, Pick->Count,
                    Players::PendingGrants(State));
            }
            return Pick->Cached;
        };
        const auto CanCraft = [Journal,Bag,Quote]{
            if (!CanCommand(Journal,A::StockCraft) || !Bag.IsValid()) return false;
            const auto& Last = Journal->Last();
            const auto& Snapshot = Bag->GetSnapshot();
            return Last.Inventory <= Snapshot.Revision && Last.Layout <= Snapshot.Layout.Version &&
                Last.Revision <= Journal->State().Revision && Quote().Status == Inventory::EChange::Success;
        };
        const auto Step = [](FName Tag, FText Caption, TFunction<void()> Run){
            return SNew(SButton).Tag(Tag).IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(8,5))
                .Text(Caption).OnClicked_Lambda([Run]{Run(); return FReply::Handled();});
        };
        auto Buttons = SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3,0,9,0)
            [
                SNew(STextBlock).ColorAndOpacity(Cyan).Text(INVTEXT("方材工作台"))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",14))
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Tag("StockMaterial").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                    .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(10,5))
                    .ToolTipText(INVTEXT("切换材质"))
                    .Text_Lambda([Pick]{ return FText::Format(INVTEXT("{0}  ›"), Building::Module::MaterialName(Pick->Material)); })
                    .OnClicked_Lambda([Pick]{
                        Pick->Material = Pick->Material % Stock::MaterialCount + 1;
                        return FReply::Handled();
                    })
            ];
        for (const auto& Def : Building::Module::Catalog())
        {
            const auto Shape = Def.Shape;
            Buttons->AddSlot().Padding(2,0)
            [
                SNew(SButton).Tag(FName(*FString::Printf(TEXT("StockLength%d"),Def.Size.Z)))
                    .IsFocusable(false).ButtonStyle(Button()).TextStyle(Action()).HAlign(HAlign_Center)
                    .ButtonColorAndOpacity(Ink).ContentPadding(FMargin(2,5)).Text(Def.Label)
                    .ForegroundColor_Lambda([Pick,Shape]{return FSlateColor(Pick->Shape == Shape ? Gold : Light);})
                    .OnClicked_Lambda([Pick,Shape]{Pick->Shape = Shape; return FReply::Handled();})
            ];
        }
        Buttons->AddSlot().AutoWidth()[Step("StockLess", INVTEXT("−"), [Pick]{Pick->Count = FMath::Max(1,Pick->Count-1);})];
        Buttons->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6,0)
        [
            SNew(STextBlock).ColorAndOpacity(Gold)
            .Text_Lambda([Pick]{return FText::AsNumber(Pick->Count);})
        ];
        Buttons->AddSlot().AutoWidth()[Step("StockMore", INVTEXT("+"), [Pick]{Pick->Count = FMath::Min(Stock::Capacity,Pick->Count+1);})];
        Buttons->AddSlot().AutoWidth()[Step("StockTen", INVTEXT("+10"), [Pick]{Pick->Count = FMath::Min(Stock::Capacity,Pick->Count+10);})];
        Buttons->AddSlot().AutoWidth()[Step("StockMax", INVTEXT("最大"), [Pick,Quote]{Pick->Count = FMath::Max(1,Quote().Maximum);})];
        Buttons->AddSlot().AutoWidth().Padding(6,0,0,0)
        [
            SNew(SButton).Tag("StockCraft").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
            .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).ContentPadding(FMargin(12,5))
            .Text(INVTEXT("批量加工"))
            .IsEnabled_Lambda(CanCraft)
            .ToolTipText_Lambda([Journal,Quote]{
                const auto Result = Journal.IsValid() && !Journal->State().CanAdvance(A::StockCraft)
                    ? EGHResult::JournalLimit : Inventory::InventoryResult(Quote().Status);
                return Result == EGHResult::Success ? FText::GetEmpty() : FText::FromString(ResultName(Result, A::StockCraft));
            })
            .OnClicked_Lambda([Journal,Pick,CanCraft]{
                if (CanCraft())
                    Journal->SendStockCraft(Pick->Material,Pick->Shape,Pick->Count);
                return FReply::Handled();
            })
        ];
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[Buttons]
            + SVerticalBox::Slot().AutoHeight().Padding(4,3)
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
                .Text_Lambda([Bag,Pick,Quote]{
                    if (!Bag.IsValid()) return FText::GetEmpty();
                    const auto Plan = Quote();
                    return FText::Format(INVTEXT("消耗 {0}     ·     最多可做 {1} 根     ·     随身建材仓现有 {2} 根"),
                        FText::FromString(MaterialSummary(MakeArrayView(Plan.Cost.data(),int32(Plan.Cost.size())))),
                        Plan.Maximum,Bag->GetSnapshot().StockCount(Pick->Material,Pick->Shape));
                })
            ];
    }
}
