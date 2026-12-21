#include "Inventory/SGHFieldPack.h"
#include "Building/GHBuildText.h"
#include "Inventory/SGHHotbar.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHChartStyle.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    FReply SFieldPack::ShowDesigns()
    {
        using namespace GH::ChartStyle;
        if (!View || !View->Hotbar || DismissSplit()) return FReply::Handled();
        View->Hotbar->ReloadDesigns();
        const auto& Designs = View->Hotbar->Designs();
        if (Designs.IsEmpty())
        {
            Message = Building::BuildText::Label(TEXT("先在蓝图中记录并保存一组构件"),TEXT("Save a design in Plans first"));
            return FReply::Handled();
        }
        auto List = SNew(SScrollBox);
        for (int32 Index = 0; Index < Designs.Num(); ++Index)
        {
            const FBinding Choice = Designs[Index];
            List->AddSlot().Padding(1,2)
            [
                SNew(SBorder).Tag(FName(*FString::Printf(TEXT("BagDesign%d"),Index)))
                .BorderImage(Frame()).Padding(10,6).Cursor(EMouseCursor::Hand)
                .ToolTipText(Building::BuildText::Label(TEXT("单击取用，或拖到场景、快捷格"),TEXT("Click to select, or drag into the world or hotbar")))
                .OnMouseButtonDown_Lambda([this,Choice](const FGeometry&,const FPointerEvent& Mouse)
                {
                    if (!DragValid() || Mouse.GetEffectingButton() != EKeys::LeftMouseButton || View->PressedEntry)
                        return ClosePopup();
                    HidePopup();
                    View->DragDesign = Choice;
                    return View->PressEntry(EEntry::Empty,Mouse);
                })
                [
                    SNew(STextBlock).ColorAndOpacity(Cyan).AutoWrapText(true)
                    .Text(View->Hotbar->DesignName(Choice.Design))
                ]
            ];
        }
        ShowPopup(SNew(SBorder).BorderImage(Frame()).Padding(8)
            [SNew(SBox).WidthOverride(255).MaxDesiredHeight(340)[List]],
            FSlateApplication::Get().GetCursorPos(),true);
        return FReply::Handled();
    }
}
