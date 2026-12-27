#include "Inventory/SGHHotbar.h"
#include "Building/GHBuildIcons.h"
#include "Building/GHBuildText.h"
#include "Settings/GHPlayerSettings.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Inventory/SGHFieldPack.h"
#include "Building/GHBlueprintLibrary.h"
#include "Galaxy/GHChartStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::ChartStyle;

    void SHotbar::Construct(const FArguments& Args, TSharedRef<FHotbar> InModel, TSharedRef<SFieldPack> Backpack)
    {
        Bindings = InModel;
        Bindings->Select({});
        Bindings->ClearTarget();
        ReloadDesigns();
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
                    .ToolTipText_Lambda([this,I] { return Bindings->Describe(I); })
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
                                return Bindings->TargetIndex() == I && !Bindings->CanDropHere() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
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
        if (Bindings->TargetIndex() == Index) return Bindings->CanDropHere() ? &Hovered : &Invalid;
        const auto& Selected = Bindings->Selected();
        if (Selected == Bindings->Get(Index) && State(Selected) == EBindingState::Ready)
            return &Active;
        return Cells[Index] && Cells[Index]->IsHovered() ? &Hovered : &Normal;
    }

    void SHotbar::ReloadDesigns()
    {
        const auto Entries = Building::FBlueprintLibrary().List();
        Bindings->ReloadDesigns(Entries);
    }

    EBindingState SHotbar::State(const FBinding& Choice) const
    {
        return Bindings->State(Choice, Pack->Layout());
    }

    bool SHotbar::BindChoice(const FBinding& Choice)
    {
        return Bindings->BindTarget(Choice, Pack->Layout());
    }

    void SHotbar::Refresh(EEntry Active, FGHPartSpec Spec)
    {
        if (!Bindings->Selected().IsAssembly()) Bindings->Select(FBinding{Active,Spec});
        const auto& Layout = Pack->Layout();
        Bindings->Initialize(Layout);
        const bool bNowEnglish = Building::BuildText::English();
        const int32 Snapshot = LayoutVersion(Layout);
        if (Version == Snapshot && bEnglish == bNowEnglish && CachedRevision == Bindings->Revision()) return;
        bEnglish = bNowEnglish;
        CachedRevision = Bindings->Revision();
        Version = Snapshot;
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const auto Choice = Bindings->Get(I);
            if (Choice.IsAssembly())
            {
                const bool bValid = State(Choice) == EBindingState::Ready;
                Icons[I]->SetContent(
                    SNew(SBox).WidthOverride(63).HeightOverride(44)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                        .ColorAndOpacity(bValid ? Cyan : Muted).Text(bValid ? Bindings->Describe(I) : INVTEXT("已失效"))
                        .AutoWrapText(true).Justification(ETextJustify::Center)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]);
                Icons[I]->SetRenderOpacity(bValid ? 1.f : .5f);
            }
            else if (Choice.Item == EEntry::Empty) Icons[I]->SetContent(SNullWidget::NullWidget);
            else
            {
                if (Choice.IsStock())
                {
                    Icons[I]->SetContent(
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Building::BuildIcons::Material(Choice.Spec.Material,32)]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SBox).WidthOverride(63).HeightOverride(19)
                            [
                                SNew(SScaleBox).StretchDirection(EStretchDirection::DownOnly)
                                [
                                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                                    .ColorAndOpacity(Light)
                                    .Text(Choice.Name())
                                ]
                            ]
                        ]);
                }
                else Icons[I]->SetContent(Pack->Art(Choice.Item,51));
                Icons[I]->SetRenderOpacity(State(Choice) == EBindingState::Ready ? 1.f : .32f);
            }
        }
    }

    bool SHotbar::PointAt(FVector2D Point, const FBinding& Choice)
    {
        if (!GetCachedGeometry().IsUnderLocation(Point))
        {
            Bindings->ClearTarget();
            return false;
        }
        int32 Target = INDEX_NONE;
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            if (!Cells[I]->GetCachedGeometry().IsUnderLocation(Point)) continue;
            Target = I;
            break;
        }
        const bool bSource = Choice.IsStock() || Choice.IsAssembly() || Pack->CanBind(Choice.Item);
        Bindings->PointAt(Target, bSource ? Choice : FBinding{}, Pack->Layout());
        return true;
    }
}
