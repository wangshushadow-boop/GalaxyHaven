#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildIcons.h"
#include "Building/GHBuildPresets.h"
#include "Building/GHBuildText.h"
#include "Galaxy/GHChartStyle.h"
#include "Inventory/SGHHotbar.h"
#include "Misc/Crc.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    namespace
    {
        template<class F>
        TSharedRef<SButton> PlateButton(FText Text, F Click, bool bPrimary = false)
        {
            static const FButtonStyle Style = FButtonStyle()
                .SetNormal(FSlateRoundedBoxBrush(FLinearColor::White,9.f))
                .SetHovered(FSlateRoundedBoxBrush(FLinearColor::White,9.f,ChartStyle::Cyan,1.f))
                .SetPressed(FSlateRoundedBoxBrush(FLinearColor(.72f,.85f,.9f),9.f));
            static const FLinearColor Accent(FColor(101,239,212));
            static const FLinearColor Dark(FColor(27,49,69));
            return SNew(SButton).ButtonStyle(&Style).TextStyle(ChartStyle::Action()).IsFocusable(false)
                .ButtonColorAndOpacity(bPrimary ? Accent : Dark).ForegroundColor(bPrimary ? ChartStyle::Ink : Accent)
                .HAlign(HAlign_Center).ContentPadding(FMargin(12,7)).Text(Text).OnClicked_Lambda(MoveTemp(Click));
        }
    }

    void SBlueprintPanel::ShowSet(const FBlueprintDesign& Design,const FString& Name)
    {
        HeldPlate = {};
        if (BuildPresets::ReadPlate(Design,HeldPlate.Rows,HeldPlate.bVertical,HeldPlate.LengthCm))
            HeldPlate.Material = Design.Parts[0].Spec.Material;
        if (!Badge) return;
        static const FSlateRoundedBoxBrush Shell(FLinearColor(FColor(8,23,39,238)),12.f,
            ChartStyle::Muted.CopyWithNewOpacity(.3f),1.f);
        const auto Code = Design.Parts[0].Spec.Material;
        const bool bMixed = Design.Parts.ContainsByPredicate([Code](const FPiece& Part){return Part.Spec.Material != Code;});
        const auto MaterialText = bMixed ? BuildText::Label(TEXT("混合材质"),TEXT("Mixed")) : BuildText::Material(Code);
        const auto Label = HeldPlate.Rows ?
            FText::FromString(FString::Printf(TEXT("%s · %g × %g m"),*MaterialText.ToString(),
                HeldPlate.LengthCm/100.,HeldPlate.Rows*Module::PitchCm/100.)) :
            FText::Format(INVTEXT("{0} · {1}"),MaterialText,FText::FromString(Name));
        auto Row = SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[BuildIcons::Design(Design,44,34)]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(9,0)
            [SNew(SBox).MaxDesiredWidth(185)[SNew(STextBlock).ColorAndOpacity(ChartStyle::Light)
                .Text(Label).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
        if (HeldPlate.Rows)
        {
            const auto Adjust = PlateButton(BuildText::Label(TEXT("调整"),TEXT("Adjust")),[this]{ return EditPlate(); });
            Adjust->SetVisibility(TAttribute<EVisibility>::CreateLambda([this]{ return Quick() ? EVisibility::Visible : EVisibility::Collapsed; }));
            Adjust->SetEnabled(TAttribute<bool>::CreateLambda([this]{ return !Operation && !Registering && !View->Placements.Pending(); }));
            Row->AddSlot().AutoWidth().VAlign(VAlign_Center)
            [Adjust];
        }
        Badge->SetContent(SNew(SBorder).BorderImage(&Shell).Padding(9,5)[Row]);
    }

    FReply SBlueprintPanel::EditPlate()
    {
        if (!Quick() || !HeldPlate.Rows || bPressed || VolumeBase || Operation || Registering || View->Placements.Pending())
            return FReply::Handled();
        DraftPlate = HeldPlate;
        Entries = Library.List();
        Notice.Reset();
        return Switch(EMode::Plate);
    }

    TSharedRef<SWidget> SBlueprintPanel::PlateEditor()
    {
        using BuildText::Label;
        const auto& P = DraftPlate;
        const auto Draft = MakeShared<FBlueprintDesign>(BuildPresets::Make(0,P.Material,P.Rows,P.bVertical,P.LengthCm));
        const double Width = P.Rows * Module::PitchCm / 100.;
        const auto Kind = P.bVertical ? Label(TEXT("立板"),TEXT("Panel")) : Label(TEXT("平板"),TEXT("Plate"));
        const FString Caption = FString::Printf(TEXT("%s %s %g×%g m"),*BuildText::Material(P.Material).ToString(),
            *Kind.ToString(),P.LengthCm/100.,Width);
        const auto Change = [this](int32 Step)
        {
            if (Step) DraftPlate.Rows = FMath::Clamp(DraftPlate.Rows+Step,1,20);
            else DraftPlate.bVertical = !DraftPlate.bVertical;
            Notice.Reset();
            Refresh();
            return FReply::Handled();
        };
        const auto Less = PlateButton(INVTEXT("−"),[Change]{ return Change(-1); });
        const auto More = PlateButton(INVTEXT("+"),[Change]{ return Change(1); });
        Less->SetEnabled(P.Rows > 1);
        More->SetEnabled(P.Rows < 20);
        TArray<uint8> Data;
        EncodeBlueprint(*Draft,Data);
        const uint32 Digest = FCrc::MemCrc32(Data.GetData(),Data.Num());
        const bool bSaved = Entries.ContainsByPredicate([&](const FBlueprintEntry& Entry)
        {
            TArray<uint8> Other;
            return Entry.Digest == Digest && EncodeBlueprint(Entry.Design,Other) && Data == Other;
        });
        const auto Copy = PlateButton(bSaved ? Label(TEXT("已保存"),TEXT("Saved")) :
            Label(TEXT("保存组合"),TEXT("Save set")),[this,Draft,Kind,Width]
        {
            if (Mode != EMode::Plate) return FReply::Handled();
            const auto Name = FString::Printf(TEXT("%s %g×%g m"),*Kind.ToString(),DraftPlate.LengthCm/100.,Width);
            FString Unique = Name;
            for (int32 I = 2; Entries.ContainsByPredicate([&Unique](const auto& Item){ return Item.Name == Unique; }); ++I)
                Unique = FString::Printf(TEXT("%s (%d)"),*Name,I);
            FBlueprintEntry Entry;
            if (Library.Save(Entry,Unique,*Draft,Notice))
            {
                Entries.Add(MoveTemp(Entry));
                View->Hotbar->ReloadDesigns(Entries);
                Notice = FText::Format(Label(TEXT("已保存「{0}」"),TEXT("Saved {0}")),FText::FromString(Unique)).ToString();
                Refresh();
            }
            return FReply::Handled();
        });
        Copy->SetEnabled(!bSaved);
        const auto Done = PlateButton(Label(TEXT("完成"),TEXT("Done")),[this,Draft,Caption]
        {
            if (Mode != EMode::Plate) return FReply::Handled();
            if (HeldPlate.Rows == DraftPlate.Rows && HeldPlate.bVertical == DraftPlate.bVertical) return Back();
            // PrepareDesign 默认初始化新组合的朝向。原地调整保留当前旋转、镜像及对齐设置。
            const auto Previous = Alignment;
            const bool bMirrored = bMirror;
            if (!PrepareDesign(*Draft,Caption))
            {
                Notice = Label(TEXT("暂时无法更新组合，请稍后重试"),TEXT("Cannot update the set yet. Try again shortly.")).ToString();
                return FReply::Handled();
            }
            Alignment = Previous;
            bMirror = bMirrored;
            HeldPlate = DraftPlate;
            View->Hotbar->SetActiveDesign({});
            return Switch(EMode::Place);
        },true);
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)
                [SNew(STextBlock).Text(FText::FromString(Caption)).ColorAndOpacity(ChartStyle::Light)]
                + SHorizontalBox::Slot().AutoWidth()
                [PlateButton(INVTEXT("×"),[this]{ return Back(); })]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,8)
            [BuildIcons::Design(*Draft,200,98)]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)
                [SNew(STextBlock).Text(Label(TEXT("宽度"),TEXT("Width"))).ColorAndOpacity(ChartStyle::Light)]
                + SHorizontalBox::Slot().AutoWidth()[Less]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SBox).WidthOverride(74).HAlign(HAlign_Center)
                    [SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%g m"),Width))).ColorAndOpacity(ChartStyle::Light)]
                ]
                + SHorizontalBox::Slot().AutoWidth()[More]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,10)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(0,0,6,0)
                [SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Summary(Draft->Parts))).ColorAndOpacity(ChartStyle::Muted)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [PlateButton(P.bVertical ? Label(TEXT("平铺"),TEXT("Lay flat")) : Label(TEXT("竖放"),TEXT("Stand up")),
                    [Change]{ return Change(0); })]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().Padding(0,0,4,0)[Copy]
                + SHorizontalBox::Slot().Padding(4,0,0,0)[Done]
            ];
    }
}
