#include "UI/Inventory/GHItemControls.h"
#include "UI/Building/GHBuildText.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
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

    TSharedRef<SWidget> QuantityButtons(int32 Count, TAttribute<int32> Current, TFunction<FReply(int64)> Select)
    {
        auto Buttons = SNew(SHorizontalBox);
        const auto Add = [&](FText Name, int32 Value, bool bRelative = false)
        {
            Buttons->AddSlot().Padding(1,0)
            [
                SNew(SButton).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonColorAndOpacity(Panel).ContentPadding(FMargin(0,4))
                .OnClicked_Lambda([Select,Current,Value,bRelative] {
                    return Select(bRelative ? int64(Current.Get())+Value : Value);
                })
                [MakeCaption(Name,10,Light,false)]
            ];
        };
        Add(INVTEXT("－"),-1,true);
        Add(Building::BuildText::Label(TEXT("一份"),TEXT("One")),1);
        Add(Building::BuildText::Label(TEXT("一半"),TEXT("Half")),Count/2);
        Add(Building::BuildText::Label(TEXT("全部"),TEXT("All")),Count);
        Add(INVTEXT("＋"),1,true);
        return Buttons;
    }
}
