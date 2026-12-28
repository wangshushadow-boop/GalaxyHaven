#include "UI/Inventory/GHItemControls.h"
#include "UI/Building/GHBuildText.h"
#include "UI/GHUIStyle.h"
#include "Inventory/GHBagSlots.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::UIStyle;

    const FSlateBrush* Card(bool bSelected)
    {
        static const FSlateRoundedBoxBrush Normal(FLinearColor(FColor(8,35,49)),7.f,FLinearColor(FColor(59,124,144)),1.f);
        static const FSlateRoundedBoxBrush Active(FLinearColor(FColor(11,63,70)),7.f,Cyan,2.f);
        return bSelected ? &Active : &Normal;
    }

    void MoveDragIcon(const SWidget& Layer, SWidget& Icon, FVector2D Point)
    {
        // 图标由 Slate 居中排版，从拖动层中心平移到鼠标，不依赖图标尺寸或窗口缩放。
        const auto& Geo = Layer.GetTickSpaceGeometry();
        const FVector2f Local(Geo.AbsoluteToLocal(Point));
        Icon.SetRenderTransform(FSlateRenderTransform(Local - FVector2f(Geo.GetLocalSize()) * .5f));
    }

    TSharedRef<SWidget> QuantityPicker(const FGHBagSlot& Stack, TAttribute<int32> Current,
        TFunction<void(int32)> Changed, FName InputTag)
    {
        const int32 Count = Stack.Count;
        const auto Select = [Stack, Changed = MoveTemp(Changed)](int64 Value)
        {
            Changed(Stack.SelectQuantity(Value));
        };
        auto Rows = SNew(SVerticalBox);
        if (InputTag.IsNone())
        {
            Rows->AddSlot().AutoHeight().Padding(5,6,5,4)
            [
                SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                .Text_Lambda([Current,Count] {
                    return FText::Format(Building::BuildText::Label(TEXT("操作数量    {0} / {1}"),TEXT("Quantity    {0} / {1}")),
                        Current.Get(),Count);
                })
            ];
        }
        else
        {
            // 只剩一份时禁用输入，仍为 Slate 滑条保留非零绘制区间。
            const int32 SliderMax = FMath::Max(2,Count);
            Rows->AddSlot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [MakeCaption(Building::BuildText::Label(TEXT("数量"),TEXT("Quantity")),11,Light,false)]
                + SHorizontalBox::Slot().AutoWidth().Padding(9,0)
                [
                    SNew(SSpinBox<int32>).Tag(InputTag).IsEnabled(Count > 1)
                    .MinValue(1).MaxValue(Count).MaxSliderValue(SliderMax).Delta(1)
                    .MinDesiredWidth(90).Justification(ETextJustify::Center).BroadcastValueChangesPerKey(true)
                    .Value(Current).OnValueChanged_Lambda(Select)
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [MakeCaption(FText::Format(INVTEXT("/ {0}"),Count),11,Gold,false)]
            ];
            Rows->AddSlot().AutoHeight().Padding(0,8)
            [
                SNew(SSlider).IsFocusable(false).IsEnabled(Count > 1)
                .MinValue(1).MaxValue(float(SliderMax)).StepSize(1)
                .Value_Lambda([Current]{ return float(Current.Get()); })
                .OnValueChanged_Lambda([Select](float Value){ Select(FMath::RoundToInt(Value)); })
            ];
        }

        auto Buttons = SNew(SHorizontalBox);
        const auto Add = [&](FText Name, int32 Value, bool bRelative = false)
        {
            Buttons->AddSlot().Padding(1,0)
            [
                SNew(SButton).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonColorAndOpacity(Panel).ContentPadding(FMargin(0,4))
                .OnClicked_Lambda([Select,Current,Value,bRelative] {
                    Select(bRelative ? int64(Current.Get()) + Value : Value);
                    return FReply::Handled();
                })
                [MakeCaption(Name,10,Light,false)]
            ];
        };
        Add(INVTEXT("－"),-1,true);
        Add(Building::BuildText::Label(TEXT("一份"),TEXT("One")),1);
        Add(Building::BuildText::Label(TEXT("一半"),TEXT("Half")),Count/2);
        Add(Building::BuildText::Label(TEXT("全部"),TEXT("All")),Count);
        Add(INVTEXT("＋"),1,true);
        Rows->AddSlot().AutoHeight()[Buttons];
        return Rows;
    }
}
