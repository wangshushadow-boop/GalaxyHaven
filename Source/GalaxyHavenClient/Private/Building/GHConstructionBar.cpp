#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Galaxy/GHChartStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SGHPlanetView::BuildConstructionBar()
{
    using namespace GH::ChartStyle;
    using namespace GH::Building;
    const auto Actions = SNew(SHorizontalBox);
    const auto Add = [&](FName Name, FText Label, TFunction<bool()> Visible, TFunction<FReply()> Click)
    {
        Actions->AddSlot().AutoWidth().Padding(2,0)
        [
            SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,7))
            .IsFocusable(false).Text(Label).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Visibility_Lambda([Visible] { return Visible() ? EVisibility::Visible : EVisibility::Collapsed; })
            .OnClicked_Lambda([Click] { return Click(); })
        ];
    };

    // 只显示当前构件可用的组合，普通拖动由选件和落点决定。
    using R = EGHBuildRecipe;
    const auto Preset = [&](FName Name, FText Label, EPart Kind, R Recipe)
    {
        Add(Name, Label, [this,Kind]
        {
            if (Construction.HasRecipe()) return false;
            if (Kind == EPart::StairDeck) return Part == EPart::Stairs || IsDeck(Part);
            if (Kind == EPart::Beam) return Part == EPart::Beam || Part == EPart::Post;
            return Kind == Part;
        }, [this,Kind,Recipe] { return SelectConstruction(Recipe,Kind); });
    };
    Preset("BuildPerimeter", BuildText::Label(TEXT("外沿围墙"),TEXT("Perimeter")), EPart::Wall, R::Perimeter);
    Preset("BuildPair", BuildText::Label(TEXT("对墙"),TEXT("Facing walls")), EPart::Wall, R::Pair);
    Preset("BuildPosts", BuildText::Label(TEXT("四角柱"),TEXT("Corners")), EPart::Post, R::Frame);
    Preset("BuildBraced", BuildText::Label(TEXT("加固柱架"),TEXT("Braced frame")), EPart::Post, R::Braced);
    Preset("BuildFrame", BuildText::Label(TEXT("柱梁"),TEXT("Frame")), EPart::Beam, R::Frame);
    Preset("BuildStairwell", BuildText::Label(TEXT("梯间"),TEXT("Stairwell")), EPart::StairDeck, R::Stairwell);
    Add("SampleMember", BuildText::Label(TEXT("取单件"),TEXT("Single piece")), [this] { return Construction.HasRecipe(); },
        [this] { return SelectPart(Part); });
    Add("RecordSelection", BuildText::Label(TEXT("框选保存"),TEXT("Save set")),
        [this] { return bNetworkPlayer && !Construction.HasRecipe(); }, [this] { return OpenBlueprints(); });
    for (int32 Step : {-1, 1})
        Add(Step < 0 ? "Lower" : "Raise", Step < 0 ? BuildText::Label(TEXT("降低"),TEXT("Lower")) : BuildText::Label(TEXT("抬高"),TEXT("Raise")),
            [this] { return Part == EPart::Foundation && !Placement.TargetId; },
            [this,Step] { return RotatePart(Step,false,true); });

    // 以板的局部 +X 为上、+Y 为右。角和边沿用正式选位编号，中心返回自动选点。
    const auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(1));
    const FIntPoint Positions[] = {{2,0},{2,2},{0,2},{0,0},{1,0},{2,1},{1,2},{0,1},{1,1}};
    for (int32 I = 0; I < UE_ARRAY_COUNT(Positions); ++I)
    {
        const bool bCenter = I == 8;
        const auto Slot = [this,I,bCenter] { return bCenter ? INDEX_NONE : Part == EPart::Post ? I : I%4; };
        Grid->AddSlot(Positions[I].X,Positions[I].Y)
        [
            SNew(SBox).WidthOverride(22).HeightOverride(18)
            .Visibility_Lambda([this,I] { return I < 4 && Part != EPart::Post ? EVisibility::Hidden : EVisibility::Visible; })
            [
                SNew(SButton).ButtonStyle(Button()).Tag(FName(*FString::Printf(TEXT("BuildAnchor%d"),I)))
                .IsFocusable(false).ContentPadding(0).HAlign(HAlign_Center).VAlign(VAlign_Center)
                .ToolTipText(bCenter ? BuildText::Label(TEXT("自动选择最近接点"),TEXT("Nearest anchor")) :
                    I < 4 ? BuildText::Label(TEXT("选择板角"),TEXT("Choose corner")) :
                    BuildText::Label(TEXT("选择板边"),TEXT("Choose edge")))
                .ButtonColorAndOpacity_Lambda([this,Slot,bCenter]() -> FSlateColor
                {
                    if (Placement.PreferredSlot == Slot()) return Gold;
                    if (!bCenter && Placement.LastSlot == Slot()) return Cyan;
                    return Panel;
                })
                .OnClicked_Lambda([this,Slot]
                {
                    Placement.ReleaseSnap();
                    Placement.PreferredSlot = Slot();
                    ClearBuildPreview();
                    return FReply::Handled().SetUserFocus(SharedThis(this));
                })
                [
                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                    .ColorAndOpacity_Lambda([this,Slot]() -> FSlateColor
                    {
                        return Placement.PreferredSlot == Slot() || Placement.LastSlot == Slot() ? Ink : Light;
                    })
                    .Text(bCenter ? INVTEXT("A") : I < 4 ? INVTEXT("+") : I % 2 ? INVTEXT("|") : INVTEXT("—"))
                ]
            ]
        ];
    }

    return SNew(SBorder).Tag(TEXT("ConstructionBar")).BorderImage(Frame()).Padding(5)
        .Visibility(EVisibility::SelfHitTestInvisible)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(7,0).VAlign(VAlign_Center)
            [
                SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                .Text_Lambda([this] { return FText::Format(BuildText::Label(TEXT("{0} 取样    {1} 取消"),TEXT("{0} Sample    {1} Cancel")),
                    Preferences->Label(EKeys::MiddleMouseButton), Preferences->Label(EKeys::RightMouseButton)); })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(3,0)
            [
                SNew(SBox).Visibility_Lambda([this]
                {
                    return SlotCount(Part) && !Construction.HasRecipe() ? EVisibility::Visible : EVisibility::Collapsed;
                })[Grid]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Actions]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Tag(TEXT("Section")).ButtonStyle(Button()).TextStyle(Action())
                .ContentPadding(FMargin(8,7)).IsFocusable(false).Text(BuildText::Label(TEXT("自动剖视"),TEXT("Cutaway")))
                .ToolTipText(BuildText::Label(TEXT("淡化镜头与落点之间的遮挡，保留碰撞和射线"),TEXT("Fade obstructions between camera and placement. Collision stays active.")))
                .ButtonColorAndOpacity_Lambda([this]() -> FSlateColor { return Construction.bSection ? Gold : Ink; })
                .ForegroundColor_Lambda([this]() -> FSlateColor { return Construction.bSection ? Ink : Light; })
                .OnClicked_Lambda([this]
                {
                    Construction.bSection = !Construction.bSection;
                    UpdateSection();
                    return FReply::Handled().SetUserFocus(SharedThis(this));
                })
            ]
        ];
}
