#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Building/GHBuildIcons.h"
#include "Building/GHBuildPresets.h"
#include "Building/GHBuildRequest.h"
#include "UI/Building/GHBuildText.h"
#include "UI/Building/SGHBuildTile.h"
#include "Brushes/SlateNoResource.h"
#include "Framework/Application/SlateApplication.h"
#include "UI/GHUIStyle.h"
#include "UI/GHUILayout.h"
#include "UI/SGHMovableWindow.h"
#include "Inventory/GHStock.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Building/SBuildSurface.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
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

        FText PartName(const Pack::FBinding& Choice)
        {
            if (Choice.IsPreset()) return BuildPresets::Name(Choice.PresetIndex);
            if (Choice.Spec.Shape == EGHShape::Cube) return BuildText::Label(TEXT("单位方块"),TEXT("Cube"));
            return FText::Format(BuildText::Label(TEXT("长方体 {0}"),TEXT("Beam {0}")),
                BuildText::Shape(*Module::Find(Choice.Spec.Shape)));
        }

        FBlueprintDesign PartModel(const Pack::FBinding& Choice)
        {
            if (Choice.IsPreset()) return BuildPresets::Make(Choice.PresetIndex,Choice.Spec.Material);
            FBlueprintDesign Model;
            auto& Part = Model.Parts.AddDefaulted_GetRef();
            Part.Kind = EPart::Module;
            Part.Spec = Choice.Spec;
            Part.Rotation = 2;
            return Model;
        }

        TSharedRef<SWidget> Caption(FText Text,FLinearColor Tint,int32 Size = 10)
        {
            const auto Content = UIStyle::MakeCaption(Text, Size, Tint, Size >= 12);
            Content->SetOverflowPolicy(ETextOverflowPolicy::Ellipsis);
            return Content;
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
            return SNew(SButton).Tag(Tag).ButtonStyle(&Style).IsFocusable(false).ForegroundColor(Color).Cursor(EMouseCursor::Hand)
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
                        [Caption(FText::FromString(Dims),UIStyle::Light)]
                        + SVerticalBox::Slot().AutoHeight()[Caption(Amount,Subtle)]
                        + SVerticalBox::Slot().AutoHeight().Padding(0,5,0,0)
                        [Caption(BuildText::Label(TEXT("左键建造 · 右键换材质"),TEXT("Click to build · Right-click for material")),Subtle)]
                    ]
                ];
        }
    }

    TSharedRef<SWidget> SBlueprintPanel::HandBadge(TFunction<bool()> Show)
    {
        const auto Result = SAssignNew(Badge,SBox).Visibility_Lambda([this,Show=MoveTemp(Show)]
        {
            if (!Show())
                return EVisibility::Collapsed;
            return Held() || Session.Volume() ?
                EVisibility::HitTestInvisible : EVisibility::SelfHitTestInvisible;
        });
        return Result;
    }

    bool SBlueprintPanel::OverBadge(FVector2D Point) const
    {
        return UI::VisibleAt(Badge,Point,View);
    }

    bool SBlueprintPanel::OverPanel(FVector2D Point) const
    {
        return UI::VisibleAt(PanelBody.Pin(),Point,this);
    }

    void SBlueprintPanel::SetStock(const FGHPartSpec& Spec)
    {
        if (!Stock::ValidMaterial(Spec.Material)) return;
        LastChoice = Pack::FBinding::Stock(Spec.Material,Spec.Shape);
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
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[BuildIcons::Material(Spec.Material,34)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
                [Caption(LastChoice.Name(),UIStyle::Light,11)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(SImage).Image(FCoreStyle::Get().GetBrush("Icons.ChevronUp")).ColorAndOpacity(Subtle)]
            ]);
    }

    TSharedRef<SWidget> SBlueprintPanel::LengthMenu()
    {
        auto Rows = SNew(SVerticalBox);
        const auto Add = [&](EGHShape Shape,FText Label)
        {
            const auto Choice = Pack::FBinding::Stock(LastChoice.Spec.Material,Shape);
            const int32 Cm = int32(Module::StockCm(Shape));
            Rows->AddSlot().AutoHeight()
            [
                ActionLink(FName(*FString::Printf(TEXT("BuildLength%d"),Cm)),Label,[this,Choice]
                {
                    FSlateApplication::Get().DismissAllMenus();
                    return View->UseChoice(Choice);
                },Shape == LastChoice.Spec.Shape ? Mint : UIStyle::Light)
            ];
        };
        Add(EGHShape::None,BuildText::Label(TEXT("自动"),TEXT("Auto")));
        for (const auto& Def : Module::Catalog()) Add(Def.Shape,BuildText::Shape(Def));
        return SNew(SBorder).BorderImage(UIStyle::Frame()).Padding(5)[Rows];
    }

    Pack::FBinding SBlueprintPanel::BuiltIn(int32 Index) const
    {
        const auto Shapes = Module::Catalog();
        const uint8 Code = PartMaterials[Index];
        return Index < Shapes.Num() ? Pack::FBinding::Stock(Code,Shapes[Index].Shape) :
            Pack::FBinding::Preset(Index-Shapes.Num(),Code);
    }

    TSharedRef<SScrollBox> SBlueprintPanel::CatalogList(FName TagName, float& Offset, TSharedRef<SWidget> Content)
    {
        const auto Scroll = SNew(SScrollBox).Tag(TagName)
            .ConsumeMouseWheel(EConsumeMouseWheel::Always).AllowOverscroll(EAllowOverscroll::No)
            .OnUserScrolled_Lambda([&Offset](float Value){ Offset = Value; })
            + SScrollBox::Slot()[Content];
        Scroll->SetScrollOffset(Offset);
        return Scroll;
    }

    TSharedRef<SWidget> SBlueprintPanel::MaterialChoices()
    {
        uint8 Highlight = 0;
        if (PartMaterials.IsValidIndex(Replacing)) Highlight = PartMaterials[Replacing];
        else
        {
            const auto& Parts = Entries[Replacing-PartMaterials.Num()].Design.Parts;
            Highlight = Parts[0].Spec.Material;
            if (Parts.ContainsByPredicate([Highlight](const FPiece& P){ return P.Spec.Material != Highlight; }))
                Highlight = 0;
        }
        const auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
        for (uint8 Code=1; Code<=Stock::MaterialCount; ++Code)
        {
            Grid->AddSlot((Code-1)%3,(Code-1)/3)
            [
                SNew(SBox).HeightOverride(76)
                [
                    SNew(SBuildTile).Tag(FName(*FString::Printf(TEXT("BuildMaterial%d"),Code)))
                    .Label(BuildText::Material(Code)).Selected(Highlight == Code)
                    .OnClicked_Lambda([this,Code]{ return ChangeMaterial(Code); })
                    [BuildIcons::Material(Code,43)]
                ]
            ];
        }
        return SNew(SBox).MaxDesiredHeight(246)[CatalogList(NAME_None,MaterialScrollOffset,Grid)];
    }

    FReply SBlueprintPanel::ChangeMaterial(uint8 Code)
    {
        if (Replacing == INDEX_NONE || !Stock::ValidMaterial(Code)) return FReply::Handled();
        Notice.Reset();
        if (PartMaterials.IsValidIndex(Replacing))
        {
            if (LastChoice == BuiltIn(Replacing)) LastChoice.Spec.Material = Code;
            PartMaterials[Replacing] = Code;
        }
        else
        {
            auto& Entry = Entries[Replacing-PartMaterials.Num()];
            auto Copy = Entry.Design;
            const auto Previous = Hotbar->Model().DesignFor(Entry.Id);
            if (!BuildPresets::Recolor(Copy,Code)) return FReply::Handled();
            if (!Library.Save(Entry,Entry.Name,Copy,Notice)) return FReply::Handled();
            Hotbar->Model().ReloadDesigns(Entries,Previous);
            if (LastChoice == Previous) LastChoice = Hotbar->Model().DesignFor(Entry.Id);
        }
        return SelectTab(ETab::Parts);
    }

    TSharedRef<SWidget> SBlueprintPanel::DesignTile(int32 Index,const Pack::FBinding& Choice,
        const FBlueprintDesign& Design,const FText& Name)
    {
        TSharedPtr<SWidget> Hover;
        const auto Icon = BuildIcons::Design(Design,80,58,&Hover);
        const FString TagName = Choice.IsStock() ?
            FString::Printf(TEXT("BuildPart%d"),int32(Module::StockCm(Choice.Spec.Shape))) :
            Choice.IsPreset() ? FString::Printf(TEXT("BuildPreset%d"),Choice.PresetIndex) :
            FString::Printf(TEXT("BuildSet%d"),Index-PartMaterials.Num());
        return SNew(SBox).HeightOverride(94)
        [
            SNew(SBuildTile).Tag(FName(*TagName)).Label(Name).Selected(Choice == LastChoice)
            .OnPress_Lambda([this,Choice](const FPointerEvent& Mouse){ return Pick(Choice,Mouse); })
            .OnRightClick_Lambda([this,Index]
            {
                MaterialScrollOffset = 0.f;
                Replacing = Index;
                ConfirmDelete.Invalidate();
                Notice.Reset();
                Refresh();
                return FReply::Handled();
            })
            .Detail()[Details(Design,Name.ToString(),Hover.ToSharedRef())]
            [Icon]
        ];
    }

    TSharedRef<SWidget> SBlueprintPanel::DesignList()
    {
        const auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
        for (int32 I=0; I<PartMaterials.Num(); ++I)
        {
            const auto Choice = BuiltIn(I);
            Grid->AddSlot(I%3,I/3)[DesignTile(I,Choice,PartModel(Choice),PartName(Choice))];
        }
        for (int32 I=0; I<Entries.Num(); ++I)
        {
            const auto& Entry = Entries[I];
            const int32 Cell = PartMaterials.Num()+I;
            Grid->AddSlot(Cell%3,Cell/3)[DesignTile(Cell,Hotbar->Model().DesignFor(Entry.Id),
                Entry.Design,FText::FromString(Entry.Name))];
        }
        const int32 Last = PartMaterials.Num()+Entries.Num();
        auto Capture = SNew(SBuildTile).Tag("BlueprintRecord")
            .Label(BuildText::Label(TEXT("新建构件"),TEXT("Create")))
            .OnClicked_Lambda([this]{ return Record(); })
            [Caption(INVTEXT("＋"),Mint,22)];
        Capture->SetToolTipText(BuildText::Label(TEXT("框选并保存"),TEXT("Capture a design")));
        Grid->AddSlot(Last%3,Last/3)[SNew(SBox).HeightOverride(94)[Capture]];
        return SNew(SBox).HeightOverride(300)[CatalogList("BuildParts",PartScrollOffset,Grid)];
    }

    TSharedRef<SWidget> SBlueprintPanel::Browse()
    {
        const auto Header = SNew(SHorizontalBox);
        const auto Body = SNew(SVerticalBox);
        if (Replacing != INDEX_NONE)
        {
            Header->AddSlot().AutoWidth()[ActionLink("BuildSwapBack",INVTEXT("‹"),
                [this]{ return SelectTab(ETab::Parts); },Mint,16)];
            const bool bBuiltIn = PartMaterials.IsValidIndex(Replacing);
            const int32 Row = Replacing-PartMaterials.Num();
            const auto TitleText = bBuiltIn ? PartName(BuiltIn(Replacing)) : FText::FromString(Entries[Row].Name);
            const auto Icon = bBuiltIn ? BuildIcons::Design(PartModel(BuiltIn(Replacing)),44,32) :
                BuildIcons::Design(Entries[Row].Design,44,32);
            Header->AddSlot().AutoWidth().VAlign(VAlign_Center)[Icon];
            Header->AddSlot().VAlign(VAlign_Center).Padding(5,0)
                [Caption(FText::Format(BuildText::Label(TEXT("{0} · 更换材质"),TEXT("{0} · Material")),TitleText),
                    UIStyle::Light,12)];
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
                    [SNew(SSeparator).Thickness(2.f).SeparatorImage(&Underline)
                        .Visibility(bSelected ? EVisibility::HitTestInvisible : EVisibility::Hidden)]
                ];
            };
            AddTab(ETab::Stock,"BuildStock",BuildText::Label(TEXT("材料"),TEXT("Materials")));
            AddTab(ETab::Parts,"BuildSets",BuildText::Label(TEXT("构件"),TEXT("Parts")));
            Header->AddSlot()[SNullWidget::NullWidget];
            Header->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,6,0)
            [
                ActionLink("BuildCatalogDismantle",BuildText::Label(TEXT("拆除"),TEXT("Dismantle")),
                    [this]{ return View->SelectAction(EGHBuildAction::Dismantle,false); },UIStyle::Alert,13)
            ];
        }
        Body->AddSlot().AutoHeight().Padding(2,0)
        [
            SNew(SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
            [SGHMovableWindow::TitleBar(Header,FOnClicked::CreateSP(this,&SBlueprintPanel::Exit),"BuildClose")]
        ];
        Body->AddSlot().AutoHeight().Padding(3,0,3,9)
            [UIStyle::Divider(Subtle.CopyWithNewOpacity(.16f))];
        Body->AddSlot().AutoHeight()[Replacing != INDEX_NONE ? MaterialChoices() : Tab == ETab::Stock ? StockList() : DesignList()];
        if (Replacing >= PartMaterials.Num())
        {
            const int32 I = Replacing-PartMaterials.Num();
            Body->AddSlot().AutoHeight().Padding(0,8,0,0)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()[ActionLink("BlueprintEdit",BuildText::Label(TEXT("编辑"),TEXT("Edit")),
                    [this,I]{ return Customize(Entries[I]); },Mint)]
                + SHorizontalBox::Slot()[ActionLink("BlueprintDelete",
                    ConfirmDelete.IsValid() ? BuildText::Label(TEXT("确认删除"),TEXT("Confirm delete")) :
                    BuildText::Label(TEXT("删除"),TEXT("Delete")),
                    [this,Id=Entries[I].Id]{ return Remove(Id); },UIStyle::Alert)]
            ];
        }
        return Body;
    }
}
