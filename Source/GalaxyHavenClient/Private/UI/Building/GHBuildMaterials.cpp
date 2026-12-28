#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Building/GHBuildIcons.h"
#include "UI/Building/GHBuildText.h"
#include "UI/Building/SBuildSurface.h"
#include "UI/Building/SGHBuildTile.h"
#include "Framework/Application/SlateApplication.h"
#include "UI/GHUIStyle.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/Inventory/GHFieldPack.h"
#include "UI/Inventory/GHItemControls.h"
#include "Widgets/Input/SButton.h"
#include "UI/Inventory/SGHHotbar.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    // 一格汇总同一材质的各档方材。丢下时只转移选定规格，不换算成原料。
    class SBlueprintPanel::SMaterialInventory final : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SMaterialInventory) {}
        SLATE_END_ARGS()

        void Construct(const FArguments&, SBlueprintPanel* Owner)
        {
            Panel = Owner;
            ChildSlot
            [
                SNew(SBox).HeightOverride(3 * (TileHeight + 6))
                [
                    SNew(SOverlay)
                    + SOverlay::Slot()
                    [
                        SAssignNew(List,SScrollBox).Tag("BuildMaterials")
                        .ConsumeMouseWheel(EConsumeMouseWheel::Always).AllowOverscroll(EAllowOverscroll::No)
                        + SScrollBox::Slot()[SAssignNew(Grid,SUniformGridPanel).SlotPadding(FMargin(3))]
                    ]
                    + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                    [SAssignNew(DragIcon,SBox).Visibility(EVisibility::Collapsed)]
                    + SOverlay::Slot().VAlign(VAlign_Center)
                    [SAssignNew(Prompt,SBox).Visibility(EVisibility::Collapsed)]
                ]
            ];
            UpdateInventory();
        }

        void Tick(const FGeometry&, double, float) override { UpdateInventory(); }

        bool SupportsKeyboardFocus() const override { return Dropping != 0; }

        FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Key) override
        {
            return Dropping && Key.GetKey() == EKeys::Escape ? Finish(false) : FReply::Unhandled();
        }

        FReply OnMouseMove(const FGeometry&, const FPointerEvent& Mouse) override
        {
            if (!Dragging || !HasMouseCapture()) return FReply::Unhandled();
            const FVector2D Point = Mouse.GetScreenSpacePosition();
            if (Pack::Dragged(Start,Point))
            {
                if (!DragIcon->GetVisibility().IsVisible())
                {
                    DragIcon->SetContent(BuildIcons::Material(Dragging,45));
                    DragIcon->SetVisibility(EVisibility::HitTestInvisible);
                }
                Pack::MoveDragIcon(*this,*DragIcon,Point);
            }
            return FReply::Handled();
        }

        void OnMouseCaptureLost(const FCaptureLostEvent&) override
        {
            Dragging = 0;
            DragIcon->SetVisibility(EVisibility::Collapsed);
        }

        FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Mouse) override
        {
            if (!HasMouseCapture() || Mouse.GetEffectingButton() != EKeys::LeftMouseButton)
                return FReply::Unhandled();
            auto Reply = FReply::Handled().ReleaseMouseCapture().SetUserFocus(Panel->View->AsShared());
            const FVector2D Point = Mouse.GetScreenSpacePosition();
            if (!Dragging || !Current() || !Pack::Dragged(Start,Point) ||
                Panel->OverPanel(Point) ||
                (Panel->Hotbar && Panel->Hotbar->GetCachedGeometry().IsUnderLocation(Point))) return Reply;

            for (const auto& Def : Module::Catalog())
            {
                if (Bag->GetSnapshot().StockCount(Dragging,Def.Shape) <= 0) continue;
                Dropping = Dragging;
                Panel->StockAmount = Prompt;
                List->SetVisibility(EVisibility::Collapsed);
                Prompt->SetVisibility(EVisibility::Visible);
                SelectLength(Def.Shape);
                return Reply.SetUserFocus(AsShared());
            }
            return Reply;
        }

    private:
        static constexpr float TileHeight = 94;
        SBlueprintPanel* Panel = nullptr;
        TWeakObjectPtr<UGHInventoryComponent> Bag;
        TSharedPtr<SScrollBox> List;
        TSharedPtr<SUniformGridPanel> Grid;
        TSharedPtr<SBox> DragIcon, Prompt;
        FVector2D Start = FVector2D::ZeroVector;
        uint8 Dragging = 0, Dropping = 0;
        EGHShape Shape = EGHShape::None;
        int32 Revision = INDEX_NONE, Amount = 1;
        bool bSubmitted = false;

        bool Current() const { return Bag.IsValid() && Revision == Bag->GetSnapshot().Revision; }

        void UpdateInventory()
        {
            if (!Bag.IsValid() && Panel->Player.IsValid())
                Bag = Panel->Player->FindComponentByClass<UGHInventoryComponent>();
            if (bSubmitted && Bag.IsValid() && !Bag->DropFeedback.IsEmpty())
            {
                Panel->Report(Bag->DropFeedback);
                bSubmitted = false;
            }
            const auto* Snapshot = Bag.IsValid() ? &Bag->GetSnapshot() : nullptr;
            const int32 Next = Snapshot ? Snapshot->Revision : 0;
            if (Next == Revision) return;
            bSubmitted = false;
            if (Dropping)
            {
                if (HasKeyboardFocus() || HasFocusedDescendants())
                    FSlateApplication::Get().SetKeyboardFocus(Panel->View->AsShared());
                Finish(false);
                Panel->Report(BuildText::Label(TEXT("库存已更新，请重新选择"),TEXT("Inventory changed. Select again.")));
            }
            Dragging = 0;
            DragIcon->SetVisibility(EVisibility::Collapsed);
            Revision = Next;
            Grid->ClearChildren();
            int32 Position = 0;
            for (uint8 Code = 1; Snapshot && Code <= Stock::MaterialCount; ++Code)
            {
                int32 Total = 0;
                for (const auto& Def : Module::Catalog()) Total += Snapshot->StockCount(Code,Def.Shape);
                if (Total <= 0) continue;
                Grid->AddSlot(Position%3,Position/3)
                [
                    SNew(SBox).HeightOverride(TileHeight)
                    [
                        SNew(SBuildTile).Tag(FName(*FString::Printf(TEXT("StockMaterial%d"),Code)))
                        .Label(FText::Format(INVTEXT("{0}\n×{1}"),BuildText::Material(Code),Total))
                        .OnPress_Lambda([this,Code](const FPointerEvent& Mouse) {
                            if (!Current() || Dropping) return FReply::Handled();
                            Panel->Notice.Reset();
                            Dragging = Code;
                            Start = Mouse.GetScreenSpacePosition();
                            // 只捕获拖拽，弹出数量输入框时再转交键盘焦点。
                            return FReply::Handled().CaptureMouse(AsShared());
                        })
                        .Detail()[Description(Code,Total,*Snapshot)]
                        [BuildIcons::Material(Code,43)]
                    ]
                ];
                ++Position;
            }
            // 填满最后一行。空格无物品身份，不响应悬停和点击。
            const int32 Slots = FMath::Max(9,FMath::DivideAndRoundUp(Position,3)*3);
            for (; Position < Slots; ++Position)
                Grid->AddSlot(Position%3,Position/3)
                [
                    SNew(SBox).HeightOverride(TileHeight).Visibility(EVisibility::HitTestInvisible)
                    [SNew(SBorder).BorderImage(Pack::Card())]
                ];
        }

        static TSharedRef<SWidget> Description(uint8 Code, int32 Total, const FGHInventorySnapshot& Snapshot)
        {
            using namespace UIStyle;
            Inventory::FAmounts Units{};
            Stock::GetIngredients(Code,EGHShape::Cube,Units);
            FString Inputs, Sizes;
            for (int32 I=0; I<Inventory::ResourceCount; ++I)
            {
                if (!Units[I]) continue;
                if (!Inputs.IsEmpty()) Inputs += TEXT(" + ");
                Inputs += BuildText::Ingredient(I);
            }
            for (const auto& Def : Module::Catalog())
            {
                const int32 Count = Snapshot.StockCount(Code,Def.Shape);
                if (Count > 0) Sizes += FString::Printf(TEXT("%s × %d    "),*Def.Label.ToString(),Count);
            }
            FPartGeometry Cube;
            Cube.Kind = EPart::Module;
            Cube.Spec.Shape = EGHShape::Cube;
            Cube.Spec.Material = Code;
            const auto Intro = BuildText::Label(TEXT("在营地用{0}加工的方材。每个单位方块重 {1} kg。"),
                TEXT("Building stock crafted from {0} at camp. Each unit cube weighs {1} kg."));
            return SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).ColorAndOpacity(Cyan).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                    .Text(FText::Format(INVTEXT("{0}  × {1}"),BuildText::Material(Code),Total))]
                + SVerticalBox::Slot().AutoHeight().Padding(0,5)
                [SNew(STextBlock).ColorAndOpacity(Light).WrapTextAt(234)
                    .Text(FText::Format(Intro,FText::FromString(Inputs),Cube.MassKg()))]
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).ColorAndOpacity(Gold).WrapTextAt(234).Text(FText::FromString(Sizes))]
                + SVerticalBox::Slot().AutoHeight().Padding(0,6,0,0)
                [SNew(STextBlock).ColorAndOpacity(Muted)
                    .Text(BuildText::Label(TEXT("拖出面板选择丢下数量"),TEXT("Drag out to choose how many to drop")))];
        }

        FReply SelectLength(EGHShape Next)
        {
            using namespace UIStyle;
            if (!Current()) return Finish(false);
            Shape = Next;
            Amount = 1;
            const auto& Snapshot = Bag->GetSnapshot();
            const int32 Count = Snapshot.StockCount(Dropping,Shape);
            if (Count < 1) return Finish(false);
            auto Lengths = SNew(SHorizontalBox);
            for (const auto& Def : Module::Catalog())
            {
                if (Snapshot.StockCount(Dropping,Def.Shape) <= 0) continue;
                Lengths->AddSlot().Padding(1,0)
                [
                    SNew(SButton).Tag(FName(*FString::Printf(TEXT("DropLength%d"),Def.Size.Z)))
                    .ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center).Text(Def.Label)
                    .ButtonColorAndOpacity(Shape == Def.Shape ? Cyan : UIStyle::Panel)
                    .ForegroundColor(Shape == Def.Shape ? Ink : Light).ContentPadding(FMargin(2,5))
                    .OnClicked(this,&SMaterialInventory::SelectLength,Def.Shape)
                ];
            }
            // 只有一件时锁定数量。Slate 滑条的绘制区间仍需有长度。
            const int32 SliderMax = FMath::Max(2,Count);
            Prompt->SetContent(SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                    .Text(FText::Format(BuildText::Label(TEXT("丢下{0}"),TEXT("Drop {0}")),BuildText::Material(Dropping)))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,10)[Lengths]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [SNew(STextBlock).ColorAndOpacity(Light).Text(BuildText::Label(TEXT("数量"),TEXT("Quantity")))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(9,0)
                    [
                        SNew(SSpinBox<int32>).Tag("StockDropCount").IsEnabled(Count > 1)
                        .MinValue(1).MaxValue(Count).MaxSliderValue(SliderMax).Delta(1)
                        .MinDesiredWidth(90).Justification(ETextJustify::Center).BroadcastValueChangesPerKey(true)
                        .Value_Lambda([this]{ return Amount; })
                        .OnValueChanged_Lambda([this,Count](int32 N){ Amount = FMath::Clamp(N,1,Count); })
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [SNew(STextBlock).ColorAndOpacity(Gold).Text(FText::Format(INVTEXT("/ {0}"),Count))]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,8)
                [
                    SNew(SSlider).IsFocusable(false).IsEnabled(Count > 1)
                    .MinValue(1).MaxValue(float(SliderMax)).StepSize(1)
                    .Value_Lambda([this]{ return float(Amount); })
                    .OnValueChanged_Lambda([this,Count](float Value){ Amount = FMath::Clamp(FMath::RoundToInt(Value),1,Count); })
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    Pack::QuantityButtons(Count,TAttribute<int32>::CreateLambda([this]{ return Amount; }),
                        [this,Count](int64 Value) {
                            Amount = FGHBagSlot(Pack::EEntry::Stock,Count).SelectQuantity(Value);
                            return FReply::Handled();
                        })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,14,0,0)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().Padding(1,0)
                    [SNew(SButton).Tag("StockDropCancel").ButtonStyle(Button()).HAlign(HAlign_Center)
                        .ButtonColorAndOpacity(UIStyle::Panel).ForegroundColor(Light).ContentPadding(FMargin(5,6))
                        .Text(BuildText::Label(TEXT("取消"),TEXT("Cancel"))).OnClicked(this,&SMaterialInventory::Finish,false)]
                    + SHorizontalBox::Slot().Padding(1,0)
                    [SNew(SButton).Tag("StockDropConfirm").ButtonStyle(Button()).HAlign(HAlign_Center)
                        .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).ContentPadding(FMargin(5,6))
                        .Text(BuildText::Label(TEXT("确认丢下"),TEXT("Drop"))).OnClicked(this,&SMaterialInventory::Finish,true)]
                ]);
            return FReply::Handled().SetUserFocus(AsShared());
        }

        FReply Finish(bool bConfirm)
        {
            if (bConfirm && !Current())
                Panel->Report(BuildText::Label(TEXT("库存已更新，请重新选择"),TEXT("Inventory changed. Select again.")));
            else if (bConfirm && Dropping && Amount > 0 && Amount <= Bag->GetSnapshot().StockCount(Dropping,Shape))
            {
                Bag->DropFeedback = FText::GetEmpty();
                bSubmitted = true;
                Bag->ServerDropStock(Dropping,Shape,Amount,Revision);
            }
            Dropping = 0;
            Panel->StockAmount.Reset();
            Prompt->SetVisibility(EVisibility::Collapsed);
            Prompt->SetContent(SNullWidget::NullWidget);
            List->SetVisibility(EVisibility::Visible);
            return FReply::Handled().SetUserFocus(Panel->View->AsShared());
        }
    };

    TSharedRef<SWidget> SBlueprintPanel::StockList()
    {
        const auto Inventory = SNew(SMaterialInventory,this);
        StockInventory = Inventory;
        return Inventory;
    }
}
