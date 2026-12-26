#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildIcons.h"
#include "Building/GHBuildPresets.h"
#include "Building/GHBuildText.h"
#include "Building/SGHBuildTile.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHChartStyle.h"
#include "Inventory/GHStock.h"
#include "Inventory/SGHHotbar.h"
#include "Planet/SGHPlanetView.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    namespace
    {
        const FLinearColor Mint(FColor(101,239,212));
        const FLinearColor Subtle(FColor(171,195,211));

        class STabIcon final : public SLeafWidget
        {
        public:
            SLATE_BEGIN_ARGS(STabIcon) {}
            SLATE_END_ARGS()
            void Construct(const FArguments&,bool bCube) { bStock = bCube; }
            FVector2D ComputeDesiredSize(float) const override { return {18,18}; }
            int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                int32 Layer,const FWidgetStyle& Style,bool) const override
            {
                const auto Line = [&](TArray<FVector2f> Points)
                {
                    FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),MoveTemp(Points),
                        ESlateDrawEffect::None,Style.GetForegroundColor(),true,1.4f);
                };
                Line({{1,5},{9,1},{17,5},{9,9},{1,5}});
                if (bStock)
                {
                    Line({{1,5},{1,13},{9,17},{17,13},{17,5}});
                    Line({{9,9},{9,17}});
                    Line({{5,3},{13,7}});
                }
                else
                {
                    Line({{1,9},{9,13},{17,9}});
                    Line({{1,13},{9,17},{17,13}});
                }
                return Layer;
            }
        private:
            bool bStock = false;
        };

        FText PresetName(int32 Index)
        {
            if (Index == 0) return BuildText::Label(TEXT("平板"),TEXT("Panel"));
            if (Index == 1) return BuildText::Label(TEXT("门框"),TEXT("Frame"));
            return BuildText::Label(TEXT("台阶"),TEXT("Stairs"));
        }

        TSharedRef<SWidget> Caption(FText Text,FLinearColor Tint,int32 Size = 10)
        {
            return SNew(STextBlock).Text(Text).ColorAndOpacity(Tint)
                .Font(FCoreStyle::GetDefaultFontStyle(Size >= 12 ? "Bold" : "Regular",Size))
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis);
        }

        template<class F>
        TSharedRef<SWidget> ActionLink(FName Tag,FText Text,F Click,FLinearColor Color = Subtle,int32 Size = 11,
            TSharedPtr<SWidget> Icon = nullptr)
        {
            static const FButtonStyle Style = FButtonStyle()
                .SetNormal(FSlateNoResource())
                .SetHovered(FSlateRoundedBoxBrush(FLinearColor(FColor(48,74,95)),7.f))
                .SetPressed(FSlateRoundedBoxBrush(FLinearColor(FColor(37,90,99)),7.f));
            auto Content = Caption(Text,Color,Size);
            if (Icon)
                Content = SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,6,0)[Icon.ToSharedRef()]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Content];
            return SNew(SButton).Tag(Tag).ButtonStyle(&Style).IsFocusable(false).ForegroundColor(Color)
                .ContentPadding(FMargin(8,6)).HAlign(HAlign_Center).OnClicked_Lambda(MoveTemp(Click))
                [Content];
        }

        // 组合库里的位姿已经是相对基准的局部坐标，直接合并有向盒，不访问场景。
        TSharedRef<SWidget> Details(const FBlueprintDesign& Design,const FString& Name,TSharedRef<SWidget> Image)
        {
            FBox Bounds(ForceInit);
            const uint8 First = Design.Parts[0].Spec.Material;
            const double Length = Module::SpanCm(Design.Parts[0].Spec);
            bool bUniform = true, bSameLength = true;
            for (const auto& Part : Design.Parts)
            {
                bUniform &= Part.Spec.Material == First;
                bSameLength &= FMath::IsNearlyEqual(Module::SpanCm(Part.Spec),Length);
                const FVector Half = Part.Extent();
                Bounds += FBox(-Half,Half).TransformBy(Part.Pose().ToMatrixWithScale());
            }
            const FVector Size = Bounds.GetSize() / 100.;
            const FString Dims = FString::Printf(TEXT("%.3g × %.3g × %.3g m"),Size.X,Size.Y,Size.Z);
            const auto Type = bUniform ? BuildText::Material(First) : BuildText::Label(TEXT("混合材质"),TEXT("Mixed"));
            const auto Amount = FText::Format(BuildText::Label(TEXT("{0} × {1} 根"),TEXT("{0} × {1} pcs")),
                bSameLength ? FText::FromString(FString::Printf(TEXT("%g m"),Length / 100.)) :
                BuildText::Label(TEXT("方材"),TEXT("Stock")),Design.Parts.Num());
            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Image]
                + SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0).VAlign(VAlign_Center)
                [
                    SNew(SBox).MaxDesiredWidth(238)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [Caption(FText::Format(INVTEXT("{0} · {1}"),Type,FText::FromString(Name)),Mint,12)]
                        + SVerticalBox::Slot().AutoHeight().Padding(0,4)
                        [Caption(FText::FromString(Dims),ChartStyle::Light)]
                        + SVerticalBox::Slot().AutoHeight()[Caption(Amount,Subtle)]
                    ]
                ];
        }
    }

    TSharedRef<SWidget> SBlueprintPanel::HandBadge()
    {
        const auto Result = SAssignNew(Badge,SBox).Visibility_Lambda([this]
        {
            const bool bStock = !Active() && View->bBuilding && View->ActionMode == EGHBuildAction::Place;
            if (!View->bWalking || View->bCampOpen || View->bBagOpen || !(Browsing() || bStock || Quick()))
                return EVisibility::Collapsed;
            return View->IsMouseLook() || bPressed || VolumeBase || Replacing != INDEX_NONE ?
                EVisibility::HitTestInvisible : EVisibility::SelfHitTestInvisible;
        });
        SetStock(Pack::FBinding::Stock(Material,StockShape).Spec);
        return Result;
    }

    bool SBlueprintPanel::OverBadge(FVector2D Point) const
    {
        return Badge && Badge->GetVisibility().IsVisible() && Badge->GetCachedGeometry().IsUnderLocation(Point);
    }

    void SBlueprintPanel::SetStock(const FGHPartSpec& Spec)
    {
        if (!Stock::ValidMaterial(Spec.Material)) return;
        Material = Spec.Material;
        StockShape = Spec.Shape;
        PendingSet = INDEX_NONE;
        bQuick = false;
        HeldPlate = {};
        if (View->Hotbar) View->Hotbar->SetActiveDesign({});
        if (!Badge) return;
        static const FButtonStyle Style = FButtonStyle()
            .SetNormal(FSlateRoundedBoxBrush(FLinearColor(FColor(8,23,39,238)),12.f,Subtle.CopyWithNewOpacity(.3f),1.f))
            .SetHovered(FSlateRoundedBoxBrush(FLinearColor(FColor(28,54,73)),12.f,Mint,1.f))
            .SetPressed(FSlateRoundedBoxBrush(FLinearColor(FColor(29,65,77)),12.f));
        Badge->SetContent(SNew(SComboButton).Tag("StockLengthMenu").ButtonStyle(&Style)
            .ForegroundColor(Subtle).ContentPadding(FMargin(9,5)).MenuPlacement(MenuPlacement_AboveAnchor)
            .HasDownArrow(false).IsFocusable(false).Method(EPopupMethod::UseCurrentWindow)
            .OnGetMenuContent(this,&SBlueprintPanel::LengthMenu)
            .ButtonContent()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[BuildIcons::Material(Material,34)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
                [Caption(Pack::FBinding::Stock(Material,StockShape).Name(),ChartStyle::Light,11)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(SImage).Image(FCoreStyle::Get().GetBrush("Icons.ChevronUp")).ColorAndOpacity(Subtle)]
            ]);
    }

    TSharedRef<SWidget> SBlueprintPanel::LengthMenu()
    {
        auto Rows = SNew(SVerticalBox);
        const auto Add = [&](EGHShape Shape,FText Label)
        {
            const auto Choice = Pack::FBinding::Stock(Material,Shape);
            const int32 Cm = int32(Module::StockCm(Shape));
            Rows->AddSlot().AutoHeight()
            [
                ActionLink(FName(*FString::Printf(TEXT("BuildLength%d"),Cm)),Label,[this,Choice]
                {
                    FSlateApplication::Get().DismissAllMenus();
                    Tab = ETab::Stock;
                    if (Browsing()) Close();
                    return View->UseEntry(Choice.Item,false,Choice.Spec);
                },Shape == StockShape ? Mint : ChartStyle::Light)
            ];
        };
        Add(EGHShape::None,BuildText::Label(TEXT("自动"),TEXT("Auto")));
        for (const auto& Def : Module::Catalog()) Add(Def.Shape,BuildText::Shape(Def));
        return SNew(SBorder).BorderImage(ChartStyle::Frame()).Padding(5)[Rows];
    }

    TSharedRef<SWidget> SBlueprintPanel::StockList()
    {
        uint8 Highlight = Material;
        if (Replacing != INDEX_NONE)
        {
            if (Replacing < PresetCount) Highlight = Overrides[Replacing] ? Overrides[Replacing] : Material;
            else
            {
                const auto& Parts = Entries[Replacing-PresetCount].Design.Parts;
                Highlight = Parts[0].Spec.Material;
                if (Parts.ContainsByPredicate([Highlight](const FPiece& P){ return P.Spec.Material != Highlight; }))
                    Highlight = 0;
            }
        }
        const auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
        for (uint8 Code=1; Code<=Stock::MaterialCount; ++Code)
        {
            FOnClicked Swap;
            SBuildTile::FTilePress TilePress;
            if (Replacing != INDEX_NONE) Swap = FOnClicked::CreateLambda([this,Code]{ return ChangeMaterial(Code); });
            else TilePress = SBuildTile::FTilePress::CreateLambda([this,Code](const FPointerEvent& Mouse)
            {
                return Pick(Pack::FBinding::Stock(Code,StockShape),Mouse);
            });
            Grid->AddSlot((Code-1)%3,(Code-1)/3)
            [
                SNew(SBox).HeightOverride(76)
                [
                    SNew(SBuildTile).Tag(FName(*FString::Printf(TEXT("StockMaterial%d"),Code)))
                    .Label(BuildText::Material(Code)).Selected(Highlight == Code)
                    .OnPress(TilePress).OnClicked(Swap)
                    [BuildIcons::Material(Code,43)]
                ]
            ];
        }
        return Grid;
    }

    FReply SBlueprintPanel::ChangeMaterial(uint8 Code)
    {
        if (Replacing == INDEX_NONE) return FReply::Handled();
        Notice.Reset();
        if (Replacing < PresetCount)
        {
            Overrides[Replacing] = Code;
            ShowSet(BuildPresets::Make(Replacing,Code),PresetName(Replacing).ToString());
        }
        else
        {
            auto& Entry = Entries[Replacing-PresetCount];
            auto Copy = Entry.Design;
            const auto Previous = View->Hotbar->DesignFor(Entry.Id);
            if (!BuildPresets::Recolor(Copy,Code)) return FReply::Handled();
            if (!Library.Save(Entry,Entry.Name,Copy,Notice)) return FReply::Handled();
            View->Hotbar->ReloadDesigns(Entries,Previous);
            ShowSet(Entry.Design,Entry.Name);
        }
        // 浏览时只换本地缩略图，收起目录或点取后才登记组合。
        bQuick = false;
        PendingSet = Replacing;
        View->Hotbar->SetActiveDesign({});
        return SelectTab(ETab::Personal);
    }

    FReply SBlueprintPanel::UsePreset(int32 Index)
    {
        const auto Design = BuildPresets::Make(Index,Overrides[Index] ? Overrides[Index] : Material);
        if (!PrepareDesign(Design,PresetName(Index).ToString()))
        {
            Notice = BuildText::Label(TEXT("组合暂不可用，请稍后重试"),TEXT("Set unavailable. Try again shortly.")).ToString();
            return FReply::Handled();
        }
        View->Hotbar->SetActiveDesign({});
        return Equip();
    }

    TSharedRef<SWidget> SBlueprintPanel::DesignTile(int32 Index,const FBlueprintDesign& Design,const FString& Name)
    {
        const bool bPreset = Index < PresetCount;
        const int32 Row = Index - PresetCount;
        TSharedPtr<SWidget> Hover;
        const auto Icon = BuildIcons::Design(Design,80,58,&Hover);
        const FName WidgetTag(bPreset ? *FString::Printf(TEXT("BuildPreset%d"),Index) :
            *FString::Printf(TEXT("BuildSet%d"),Row));
        FOnClicked Click;
        SBuildTile::FTilePress TilePress;
        if (bPreset) Click = FOnClicked::CreateLambda([this,Index]{ return UsePreset(Index); });
        else TilePress = SBuildTile::FTilePress::CreateLambda(
            [this,Choice=View->Hotbar->DesignFor(Entries[Row].Id)](const FPointerEvent& Mouse)
            {
                return Pick(Choice,Mouse);
            });
        return SNew(SBox).HeightOverride(94)
        [
            SNew(SBuildTile).Tag(WidgetTag).Label(FText::FromString(Name)).Selected(PendingSet == Index)
            .OnClicked(Click).OnPress(TilePress)
            .OnRightClick_Lambda([this,Index]
            {
                Replacing = Index;
                ConfirmDelete.Invalidate();
                Notice.Reset();
                Refresh();
                return FReply::Handled();
            })
            .Detail()[Details(Design,Name,Hover.ToSharedRef())]
            [Icon]
        ];
    }

    TSharedRef<SWidget> SBlueprintPanel::DesignList()
    {
        const auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
        for (int32 I=0; I<PresetCount; ++I)
        {
            const auto Design = BuildPresets::Make(I,Overrides[I] ? Overrides[I] : Material);
            Grid->AddSlot(I,0)[DesignTile(I,Design,PresetName(I).ToString())];
        }
        const int32 Pages = FMath::Max(1,FMath::DivideAndRoundUp(Entries.Num(),3));
        DesignPage = FMath::Clamp(DesignPage,0,Pages-1);
        const auto Header = SNew(SHorizontalBox)
            + SHorizontalBox::Slot().VAlign(VAlign_Center)
            [Caption(BuildText::Label(TEXT("我的组合"),TEXT("My sets")),Subtle,11)];
        if (Pages > 1)
            Header->AddSlot().AutoWidth()[ActionLink("BuildNextSets",
                FText::FromString(FString::Printf(TEXT("%d / %d  ›"),DesignPage+1,Pages)),[this,Pages]
                {
                    DesignPage = (DesignPage+1)%Pages;
                    Refresh();
                    return FReply::Handled();
                },Mint)];
        const auto Capture = ActionLink("BlueprintRecord",INVTEXT("＋"),[this]{ return Record(); },Mint,14);
        Capture->SetToolTipText(BuildText::Label(TEXT("框选并保存"),TEXT("Capture a set")));
        Header->AddSlot().AutoWidth()[Capture];
        const auto Saved = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
        if (Entries.Num()-DesignPage*3 < 3)
            Saved->AddSlot(2,0)[SNew(SSpacer)];
        for (int32 I=DesignPage*3; I<FMath::Min(Entries.Num(),DesignPage*3+3); ++I)
        {
            const auto& Entry = Entries[I];
            if (!Entry.Error.IsEmpty() || Entry.Design.Parts.IsEmpty())
                Saved->AddSlot(I%3,0)[Caption(FText::FromString(Entry.Error),ChartStyle::Alert)];
            else Saved->AddSlot(I%3,0)[DesignTile(I+PresetCount,Entry.Design,Entry.Name)];
        }
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[Grid]
            + SVerticalBox::Slot().AutoHeight().Padding(4,6,0,0)[Header]
            + SVerticalBox::Slot().AutoHeight()[Saved];
    }

    TSharedRef<SWidget> SBlueprintPanel::Browse()
    {
        const auto Header = SNew(SHorizontalBox);
        const auto Body = SNew(SVerticalBox);
        if (Replacing != INDEX_NONE)
        {
            Header->AddSlot().AutoWidth()[ActionLink("BuildSwapBack",INVTEXT("‹"),
                [this]{ return SelectTab(ETab::Personal); },Mint,16)];
            const auto TitleText = Replacing < PresetCount ? PresetName(Replacing) :
                FText::FromString(Entries[Replacing-PresetCount].Name);
            const auto Icon = Replacing < PresetCount ?
                BuildIcons::Design(BuildPresets::Make(Replacing,Overrides[Replacing] ? Overrides[Replacing] : Material),44,32) :
                BuildIcons::Design(Entries[Replacing-PresetCount].Design,44,32);
            Header->AddSlot().AutoWidth().VAlign(VAlign_Center)[Icon];
            Header->AddSlot().VAlign(VAlign_Center).Padding(5,0)
                [Caption(FText::Format(BuildText::Label(TEXT("{0} · 更换材质"),TEXT("{0} · Material")),TitleText),
                    ChartStyle::Light,12)];
        }
        else
        {
            auto AddTab = [&](ETab Page,FName TagName,FText Label)
            {
                const bool bSelected = Page == Tab;
                static const FSlateRoundedBoxBrush Underline(Mint,1.f);
                Header->AddSlot().AutoWidth().Padding(0,0,10,0)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                    [ActionLink(TagName,Label,[this,Page]{ return SelectTab(Page); },bSelected ? Mint : Subtle,13,
                        SNew(STabIcon,Page == ETab::Stock))]
                    + SVerticalBox::Slot().AutoHeight()
                    [SNew(SBox).HeightOverride(2)[SNew(SBorder).Padding(0).BorderImage(&Underline)
                        .Visibility(bSelected ? EVisibility::HitTestInvisible : EVisibility::Hidden)]]
                ];
            };
            AddTab(ETab::Stock,"BuildStock",BuildText::Label(TEXT("材料"),TEXT("Materials")));
            AddTab(ETab::Personal,"BuildSets",BuildText::Label(TEXT("组合"),TEXT("Sets")));
            Header->AddSlot()[SNullWidget::NullWidget];
        }
        Header->AddSlot().AutoWidth()[ActionLink("BuildClose",INVTEXT("×"),[this]{ return Exit(); },Subtle,15)];
        Body->AddSlot().AutoHeight().Padding(2,0)[Header];
        static const FSlateColorBrush Divider(Subtle.CopyWithNewOpacity(.16f));
        Body->AddSlot().AutoHeight().Padding(3,0,3,9)
            [SNew(SBox).HeightOverride(1)[SNew(SBorder).Padding(0).BorderImage(&Divider)]];
        Body->AddSlot().AutoHeight()[Tab == ETab::Stock || Replacing != INDEX_NONE ? StockList() : DesignList()];
        if (Replacing >= PresetCount)
        {
            const int32 I = Replacing-PresetCount;
            Body->AddSlot().AutoHeight().Padding(0,8,0,0)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()[ActionLink("BlueprintEdit",BuildText::Label(TEXT("编辑"),TEXT("Edit")),
                    [this,I]{ return Customize(Entries[I]); },Mint)]
                + SHorizontalBox::Slot()[ActionLink("BlueprintDelete",
                    ConfirmDelete.IsValid() ? BuildText::Label(TEXT("确认删除"),TEXT("Confirm delete")) :
                    BuildText::Label(TEXT("删除"),TEXT("Delete")),
                    [this,Id=Entries[I].Id]{ return Remove(Id); },ChartStyle::Alert)]
            ];
        }
        return Body;
    }
}
