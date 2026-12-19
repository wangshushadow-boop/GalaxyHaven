#include "Inventory/SGHHotbar.h"
#include "Settings/GHPlayerSettings.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Inventory/SGHFieldPack.h"
#include "Galaxy/GHChartStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::ChartStyle;

    void SHotbar::Construct(const FArguments& Args, TSharedRef<FHotbar> Model, TSharedRef<SFieldPack> Backpack)
    {
        Bindings = Model;
        Pack = Backpack;
        const auto Row = SNew(SHorizontalBox);
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const int32 Key = (I + 1) % 10;
            Row->AddSlot().AutoWidth().Padding(2,0)
            [
                SNew(SBox).WidthOverride(76).HeightOverride(80)
                [
                    SAssignNew(Cells[I],SBorder).Padding(3).Tag(FName(*FString::Printf(TEXT("Hotbar%d"),Key)))
                    .BorderImage(this,&SHotbar::Background,I)
                    .Cursor(EMouseCursor::Hand)
                    .ToolTipText_Lambda([this,I] { return At(I) == EEntry::Empty ? FText::GetEmpty() : Label(At(I)); })
                    .OnMouseButtonDown_Lambda([Use=Args._OnUse,I](const FGeometry&,const FPointerEvent& Mouse) {
                        return Mouse.GetEffectingButton() == EKeys::LeftMouseButton && Use.IsBound() ?
                            Use.Execute(I) : FReply::Handled();
                    })
                    [
                        SNew(SOverlay)
                        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0,9,0,0)
                        [SAssignNew(Icons[I],SBox)]
                        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top)
                        [
                            SNew(SBorder).BorderImage(Frame()).Padding(5,0)
                            [
                                SNew(SScaleBox).StretchDirection(EStretchDirection::DownOnly)
                                [
                                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                                    .ColorAndOpacity(Light).Text_Lambda([Settings=Args._Preferences,Key] {
                                        static const FKey Keys[] = {EKeys::Zero,EKeys::One,EKeys::Two,EKeys::Three,
                                            EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine};
                                        return Settings ? Settings->Label(Keys[Key]) : FText::AsNumber(Key);
                                    })
                                ]
                            ]
                        ]
                        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
                        [
                            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",18))
                            .Text(INVTEXT("×")).ColorAndOpacity(Alert)
                            .Visibility_Lambda([this,I] {
                                return Target == I && !bAllowed ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
                            })
                        ]
                    ]
                ]
            ];
        }
        ChildSlot[SNew(SBorder).BorderImage(Frame()).Padding(3,5)
            .OnMouseButtonDown_Lambda([](const FGeometry&,const FPointerEvent&) { return FReply::Handled(); })[Row]];
    }

    const FSlateBrush* SHotbar::Background(int32 Index) const
    {
        static const FSlateRoundedBoxBrush Normal(FLinearColor(FColor(9,35,50,240)),6.f,Muted.CopyWithNewOpacity(.55f),1.f);
        static const FSlateRoundedBoxBrush Active(FLinearColor(FColor(247,171,36)),6.f,Gold,2.f);
        static const FSlateRoundedBoxBrush Hovered(FLinearColor(FColor(12,71,82)),6.f,Cyan,3.f);
        static const FSlateRoundedBoxBrush Invalid(Panel,6.f,Alert,2.f);
        if (Target == Index) return bAllowed ? &Hovered : &Invalid;
        if (Current != EEntry::Empty && Current == At(Index)) return &Active;
        return Cells[Index] && Cells[Index]->IsHovered() ? &Hovered : &Normal;
    }

    void SHotbar::Refresh(EEntry Active)
    {
        Current = Active;
        const auto& Layout = Pack->Layout();
        if (Version == Layout.Version || Layout.Slots.Num() != Total) return;
        Bindings->Initialize(Layout);
        Version = Layout.Version;
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const EEntry Item = At(I);
            if (Item == EEntry::Empty) Icons[I]->SetContent(SNullWidget::NullWidget);
            else
            {
                Icons[I]->SetContent(Pack->Art(Item,51));
                Icons[I]->SetRenderOpacity(FHotbar::Available(Item,Layout) ? 1.f : .32f);
            }
        }
    }

    bool SHotbar::PointAt(FVector2D Point, EEntry Item)
    {
        Target = INDEX_NONE;
        bAllowed = false;
        bOverBar = GetCachedGeometry().IsUnderLocation(Point);
        if (!bOverBar) return false;
        // 槽间隙也要吃掉松手事件，不能穿透到地面。
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            if (!Cells[I]->GetCachedGeometry().IsUnderLocation(Point)) continue;
            Target = I;
            bAllowed = Pack->CanBind(Item);
            break;
        }
        return true;
    }

    void SHotbar::Drop(EEntry Item)
    {
        if (bAllowed && Bindings->Bind(Target,Item))
        {
            Version = INDEX_NONE;
            Refresh(Current);
        }
        else Pack->Message = Target == INDEX_NONE ? INVTEXT("请拖到快捷格内") :
            INVTEXT("无法绑定，仅限手持物品、构件和建造工具");
    }

    TSharedRef<SWidget> SHotbar::DragLayer()
    {
        const auto Layer = SNew(SOverlay).Visibility(EVisibility::HitTestInvisible)
            + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top)
            [SAssignNew(DragIcon,SBox)];
        LayerRoot = Layer;
        return Layer;
    }

    void SHotbar::ShowDrag(FVector2D Point, EEntry Item)
    {
        if (DragItem != Item)
        {
            DragItem = Item;
            if (Item == EEntry::Empty) DragIcon->SetContent(SNullWidget::NullWidget);
            else DragIcon->SetContent(Pack->Art(Item,49));
        }
        if (Item != EEntry::Empty)
        {
            const auto P = LayerRoot->GetCachedGeometry().AbsoluteToLocal(Point);
            DragIcon->SetRenderTransform(FSlateRenderTransform(FVector2f(P) - FVector2f(29,86)));
        }
    }

    void SHotbar::ClearTarget()
    {
        ShowDrag(FVector2D::ZeroVector,EEntry::Empty);
        Target = INDEX_NONE;
        bAllowed = bOverBar = false;
    }
}
