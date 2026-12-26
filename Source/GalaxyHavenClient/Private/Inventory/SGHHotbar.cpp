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

    void SHotbar::Construct(const FArguments& Args, TSharedRef<FHotbar> Model, TSharedRef<SFieldPack> Backpack)
    {
        Bindings = Model;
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
                    .ToolTipText_Lambda([this,I] { return Describe(I); })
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
        if (ActiveDesign.IsDesign() ? ActiveDesign == Get(Index) :
            Current.Item != EEntry::Empty && Current == Get(Index)) return &Active;
        return Cells[Index] && Cells[Index]->IsHovered() ? &Hovered : &Normal;
    }

    void SHotbar::ReloadDesigns()
    {
        const auto Entries = Building::FBlueprintLibrary().List();
        ReloadDesigns(Entries);
    }

    FBinding SHotbar::DesignFor(FGuid Id) const
    {
        const auto* Info = Designs.Find(Id);
        return Info ? Info->Key : FBinding{};
    }

    void SHotbar::ReloadDesigns(TConstArrayView<Building::FBlueprintEntry> Entries, FBinding Recolored)
    {
        Designs.Reset();
        for (const auto& Entry : Entries)
        {
            if (!Entry.Error.IsEmpty()) continue;
            auto& Info = Designs.Add(Entry.Id);
            Info.Name = Entry.Name;
            auto& Key = Info.Key;
            Key.Item = EEntry::Assembly;
            Key.Design = Entry.Id;
            Key.Revision = Entry.Revision;
            Key.Digest = Entry.Digest;
            // 仅本次换材质的原版本跟随更新，其他失效引用仍须手动重新绑定。
            if (Recolored.IsDesign() && Recolored.Design == Key.Design)
                for (int32 I=0; I<FHotbar::Count; ++I)
                    if (Get(I) == Recolored) Bindings->Bind(I,Key);
        }
        Version = INDEX_NONE;
    }

    FText SHotbar::Describe(int32 Index) const
    {
        const auto Choice = Get(Index);
        if (!Choice.IsDesign()) return Choice.Name();
        const auto* Info = Designs.Find(Choice.Design);
        return Info && Info->Key == Choice ? FText::FromString(Info->Name) :
            INVTEXT("设计已失效，请重新绑定");
    }

    bool SHotbar::BindChoice(const FBinding& Choice)
    {
        if (!bAllowed || (!Choice.IsStock() && (!Choice.IsDesign() || DesignFor(Choice.Design) != Choice)) ||
            !Bindings->Bind(Target,Choice)) return false;
        Version = INDEX_NONE;
        Refresh(Current.Item, Current.Spec);
        return true;
    }

    void SHotbar::Refresh(EEntry Active, FGHPartSpec Spec)
    {
        Current.Item = Active;
        Current.Spec = Spec;
        const auto& Layout = Pack->Layout();
        const bool bNowEnglish = Building::BuildText::English();
        if ((Version == Layout.Version && bEnglish == bNowEnglish) || Layout.Slots.Num() != Total) return;
        bEnglish = bNowEnglish;
        Bindings->Initialize(Layout);
        Version = Layout.Version;
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const EEntry Item = At(I);
            if (Get(I).IsDesign())
            {
                const bool bValid = DesignFor(Get(I).Design) == Get(I);
                Icons[I]->SetContent(
                    SNew(SBox).WidthOverride(63).HeightOverride(44)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                        .ColorAndOpacity(bValid ? Cyan : Muted).Text(bValid ? Describe(I) : INVTEXT("已失效"))
                        .AutoWrapText(true).Justification(ETextJustify::Center)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]);
                Icons[I]->SetRenderOpacity(bValid ? 1.f : .5f);
            }
            else if (Item == EEntry::Empty) Icons[I]->SetContent(SNullWidget::NullWidget);
            else
            {
                const auto Choice = Get(I);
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
                else Icons[I]->SetContent(Pack->Art(Item,51));
                Icons[I]->SetRenderOpacity(Choice.Usable(Layout) ? 1.f : .32f);
            }
        }
    }

    bool SHotbar::PointAt(FVector2D Point, EEntry Item, bool bFromCatalog)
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
            bAllowed = bFromCatalog || Pack->CanBind(Item);
            break;
        }
        return true;
    }

    void SHotbar::Drop(EEntry Item)
    {
        if (bAllowed && BindSlot(Target,Item)) return;
        Pack->Message = Target == INDEX_NONE ? INVTEXT("请拖到快捷格内") :
            INVTEXT("可绑定手持工具、武器，或从建造面板拖入方材和组合");
    }

    bool SHotbar::BindSlot(int32 Index, EEntry Item)
    {
        if (!FHotbar::Available(Item,Pack->Layout()) || !Bindings->Bind(Index,Item)) return false;
        Version = INDEX_NONE;
        Refresh(Current.Item, Current.Spec);
        return true;
    }

    void SHotbar::ClearTarget()
    {
        Target = INDEX_NONE;
        bAllowed = bOverBar = false;
    }
}
