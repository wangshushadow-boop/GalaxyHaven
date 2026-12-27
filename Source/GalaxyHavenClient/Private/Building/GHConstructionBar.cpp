#include "Building/GHConstructionBar.h"
#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Building/GHConstruction.h"
#include "Galaxy/GHChartStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    TSharedRef<SWidget> AlignmentControls(FBuildAlignment& Alignment, bool bStock,
        TFunction<FReply(EAlignmentCommand)> Align, TFunction<void()> Update)
    {
        using namespace GH::ChartStyle;
        const auto Bar = SNew(SHorizontalBox);
        const auto Add = [&](FName Name, TFunction<FText()> Title, TFunction<FReply()> Click)
        {
            Bar->AddSlot().AutoWidth().Padding(2,0)
            [
                SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(7,5))
                .IsFocusable(false).Text_Lambda([Title]{ return Title(); }).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
                .OnClicked_Lambda([Click]{ return Click(); })
            ];
        };
        const auto Orientation = [&](EAlignmentCommand Command, FName Name, FText Title)
        {
            Add(Name,[Title]{ return Title; },[Align,Command]{ return Align(Command); });
        };
        Orientation(EAlignmentCommand::Axis,"BuildAxis",BuildText::Label(TEXT("换向"),TEXT("Orient")));
        Orientation(EAlignmentCommand::Flip,"BuildFlip",BuildText::Label(TEXT("翻面"),TEXT("Flip")));
        Orientation(EAlignmentCommand::Auto,"BuildAlign",BuildText::Label(TEXT("自动对齐"),TEXT("Align")));
        Add("BuildFree",[&Alignment]{ return Alignment.Free() ? BuildText::Label(TEXT("自由"),TEXT("Free")) :
            BuildText::Label(TEXT("吸附"),TEXT("Snap")); },[&Alignment,Update]
        {
            Alignment.ToggleSnap();
            Update();
            return FReply::Handled();
        });
        const auto Mode = [&](EGHBuildPattern Type,FName Name,FText Title)
        {
            Add(Name,[&Alignment,Title,Type]{ return Alignment.Mode() == Type ? FText::Format(INVTEXT("✓ {0}"),Title) : Title; },
                [&Alignment,Type,Update]
                {
                    Alignment.SetPattern(Type);
                    Update();
                    return FReply::Handled();
                });
        };
        Mode(EGHBuildPattern::Line,"BuildLine",BuildText::Label(TEXT("线"),TEXT("Line")));
        Mode(EGHBuildPattern::Plane,"BuildPlane",BuildText::Label(TEXT("面"),TEXT("Plane")));
        Mode(EGHBuildPattern::Volume,"BuildVolume",BuildText::Label(TEXT("体"),TEXT("Volume")));
        if (bStock) Mode(EGHBuildPattern::Span,"BuildSpan",BuildText::Label(TEXT("两点"),TEXT("Span")));
        return Bar;
    }

    TSharedRef<SWidget> AlignmentToolbar(FBuildAlignment& Alignment, const SBuildSurface* View,
        const UGHPlayerSettings* Preferences, TFunction<FText()> Item, TSharedRef<SWidget> Tools)
    {
        using namespace GH::ChartStyle;
        // 展开项向上生长，快捷提示和工具入口始终在底部。
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(SBox).Padding(0,0,0,5)
                .Visibility_Lambda([&Alignment]{ return Alignment.Expanded() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                [Tools]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(7,0).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                    .Text_Lambda([&Alignment,View,Item]
                    {
                        if (View->IsBuildFlying()) return BuildText::Label(TEXT("自由飞行"),TEXT("Free camera"));
                        if (View->IsBuildRotating())
                            return FText::Format(INVTEXT("{0}  ·  {1}"),Item(),
                                FText::FromString(FString::Printf(TEXT("%c  %.1f°"),TEXT("XYZ")[Alignment.AxisIndex()],Alignment.AngleDegrees())));
                        if (View->IsBuildLocked())
                            return FText::Format(BuildText::Label(TEXT("已锁定  {0}"),TEXT("Locked  {0}")),
                                FText::FromString(FString::Printf(TEXT("(%+d, %+d) cm"),Alignment.Offset().X,Alignment.Offset().Y)));
                        return Item();
                    })
                ]
                + SHorizontalBox::Slot().FillWidth(1.f).Padding(4,0,10,0).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",10))
                    .Text_Lambda([&Alignment,View,Preferences]
                    {
                        if (!Preferences->On(Options::EId::Hints)) return FText::GetEmpty();
                        if (View->IsBuildFlying())
                            return FText::Format(BuildText::Label(
                                TEXT("鼠标转向    {0}{1}{2}{3} 移动    {4} 降  {5} 升    {6} 加速    滚轮推拉    松开{7}停留    {8} 跟随"),
                                TEXT("Mouse Look    {0}{1}{2}{3} Move    {4} Down  {5} Up    {6} Boost    Wheel Dolly    Release {7} to stay    {8} Follow")),
                                Preferences->Label(EKeys::W),Preferences->Label(EKeys::A),Preferences->Label(EKeys::S),Preferences->Label(EKeys::D),
                                Preferences->Label(EKeys::Q),Preferences->Label(EKeys::E),Preferences->Label(EKeys::LeftShift),
                                Preferences->Label(EKeys::RightMouseButton),Preferences->Label(EKeys::Home));
                        if (View->IsBuildRotating())
                            return FText::Format(BuildText::Label(TEXT("{0}+{1}/{2}/{3} 选轴    滚轮 ±15°    Shift + 滚轮 ±1°"),
                                TEXT("{0}+{1}/{2}/{3} Axis    Wheel ±15°    Shift + Wheel ±1°")),
                                Preferences->Label(EKeys::R),Preferences->Label(EKeys::X),Preferences->Label(EKeys::Y),Preferences->Label(EKeys::Z));
                        if (View->IsBuildLocked())
                            return FText::Format(BuildText::Label(TEXT("方向键 20 cm    Shift + 方向键 1 cm    {0} 确认    {1} 解锁"),
                                TEXT("Arrows 20 cm    Shift + Arrows 1 cm    {0} Place    {1} Unlock")),
                                Preferences->Label(EKeys::LeftMouseButton),Preferences->Label(EKeys::F));
                        if (Alignment.Mode() == EGHBuildPattern::Span)
                            return FText::Format(BuildText::Label(TEXT("{0} 选两端    {1} 取消 / 按住飞行    滚轮 缩放"),
                                TEXT("{0} Pick ends    {1} Cancel / hold to fly    Wheel Zoom")),
                                Preferences->Label(EKeys::LeftMouseButton),Preferences->Label(EKeys::RightMouseButton));
                        return FText::Format(BuildText::Label(
                            TEXT("{0} 放置 / 拖铺    {1} 取消 / 按住飞行    滚轮 缩放    {2} 转90° / 按住调角    {3} 锁定    {4} 取样 / 拖移"),
                            TEXT("{0} Place / drag    {1} Cancel / hold to fly    Wheel Zoom    {2} 90° / hold to turn    {3} Lock    {4} Sample / pan")),
                            Preferences->Label(EKeys::LeftMouseButton),Preferences->Label(EKeys::RightMouseButton),
                            Preferences->Label(EKeys::R),Preferences->Label(EKeys::F),Preferences->Label(EKeys::MiddleMouseButton));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Tag("BuildTools").ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(8,5))
                    .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
                    .Text_Lambda([&Alignment]{ return Alignment.Expanded() ? BuildText::Label(TEXT("收起"),TEXT("Less")) :
                        BuildText::Label(TEXT("工具"),TEXT("Tools")); })
                    .ToolTipText_Lambda([Preferences]{ return FText::Format(BuildText::Label(
                        TEXT("{0} 取消    按住 {1} 自由放置    {2} 光标 / 环视"),TEXT("{0} Cancel    Hold {1} Free    {2} Cursor / look")),
                        Preferences->Label(EKeys::RightMouseButton),Preferences->Label(EKeys::Z),Preferences->Label(EKeys::P)); })
                    .OnClicked_Lambda([&Alignment]{ Alignment.ToggleTools(); return FReply::Handled(); })
                ]
            ];
    }
}

TSharedRef<SWidget> SGHPlanetView::BuildConstructionBar()
{
    using namespace GH::ChartStyle;
    using namespace GH::Building;
    const auto Tools = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()
        [
            AlignmentControls(Construction.Alignment, true, [this](EAlignmentCommand Command){ return AlignBuild(Command); },[this]
            {
                if (Construction.Alignment.Mode() == EGHBuildPattern::Span) UnlockPlacement();
                Construction.ChangePattern();
                ClearBuildPreview();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(3,0)
        [
            SNew(SButton).Tag("RecordSelection").ButtonStyle(Button()).TextStyle(Action())
            .ContentPadding(FMargin(8,5)).IsFocusable(false).Text(BuildText::Label(TEXT("框选保存"),TEXT("Save set")))
            .Visibility_Lambda([this]{ return bNetworkPlayer ? EVisibility::Visible : EVisibility::Collapsed; })
            .ButtonColorAndOpacity(Ink).ForegroundColor(Cyan).OnClicked(this,&SGHPlanetView::OpenBlueprints)
        ]
        + SHorizontalBox::Slot().AutoWidth()[BuildSectionButton()];
    return SNew(SBorder).Tag(TEXT("ConstructionBar")).BorderImage(Frame()).Padding(5)
        .Visibility_Lambda([this]{ return Construction.Draft().Frozen || Modes.Action() == EGHBuildAction::Place ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(SBox).Visibility_Lambda([this]{ return Construction.Draft().Frozen || (Construction.Alignment.Expanded() &&
                    Construction.Alignment.Mode() != EGHBuildPattern::Span) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                [BuildAdjustments()]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox).Visibility_Lambda([this]{ return Construction.Draft().Frozen ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; })
                [AlignmentToolbar(Construction.Alignment, this,Preferences,[this]
                {
                    if (IsBuildRotating())
                        return FText::Format(BuildText::Label(TEXT("倾角 {0}°"),TEXT("Tilt {0}°")),
                            FText::FromString(FString::Printf(TEXT("%.1f"),Construction.Alignment.TiltDegrees())));
                    if (Construction.Alignment.Mode() == EGHBuildPattern::Span) return BuildText::Label(TEXT("两点连接"),TEXT("Span"));
                    if (Construction.Draft().LengthCm)
                        return FText::Format(INVTEXT("{0} · {1} cm"),BuildText::Material(Construction.Part().Material),Construction.Draft().LengthCm);
                    return ActiveTool();
                },Tools)]
            ]
        ];
}

TSharedRef<SWidget> SGHPlanetView::BuildSectionButton()
{
    using namespace GH::ChartStyle;
    using namespace GH::Building;
    return SNew(SButton).Tag(TEXT("Section")).ButtonStyle(Button()).TextStyle(Action())
        .ContentPadding(FMargin(8,5)).IsFocusable(false).Text(BuildText::Label(TEXT("遮挡透明"),TEXT("Fade walls")))
        .ToolTipText(BuildText::Label(TEXT("自动淡化镜头和放置点之间的遮挡物，保留碰撞"),
            TEXT("Fade obstructions between camera and placement. Collision stays active.")))
        .ButtonColorAndOpacity_Lambda([this]() -> FSlateColor { return Buildings.bSection ? Gold : Ink; })
        .ForegroundColor_Lambda([this]() -> FSlateColor { return Buildings.bSection ? Ink : Light; })
        .OnClicked_Lambda([this]
        {
            Buildings.bSection = !Buildings.bSection;
            UpdateSection();
            return FReply::Handled().SetUserFocus(SharedThis(this));
        });
}

TSharedRef<SWidget> SGHPlanetView::BuildAdjustments()
{
    using namespace GH::ChartStyle;
    using namespace GH::Building;
    const auto Bar = SNew(SHorizontalBox);
    const auto Add = [&](FName Name,TFunction<bool()> Visible,TFunction<FText()> Label,TFunction<void()> Click)
    {
        Bar->AddSlot().AutoWidth().Padding(3,0)
        [
            SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(8,5))
            .IsFocusable(false).Text_Lambda([Label]{ return Label(); }).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Visibility_Lambda([Visible]{ return Visible() ? EVisibility::Visible : EVisibility::Collapsed; })
            .OnClicked_Lambda([this,Click]
            {
                Click();
                ClearBuildPreview();
                return FReply::Handled().SetUserFocus(SharedThis(this));
            })
        ];
    };
    const auto Trim = [this]{ return Construction.Draft().Frozen && Modes.Action() == EGHBuildAction::Shorten; };
    const auto Length = [this,Trim]{ return Trim() || (!Construction.Draft().Frozen && Modes.Action() == EGHBuildAction::Place &&
        Construction.Alignment.Mode() != EGHBuildPattern::Span); };
    static constexpr double Step = Module::PitchCm;
    const auto MaxLength = [this]{ return Construction.MaxLength(); };
    Add("BuildRetain",Trim,[this]
    {
        if (!Construction.Draft().OtherMaxCm)
            return Construction.Draft().bCutStart ? BuildText::Label(TEXT("仅可保留末端"),TEXT("End only")) :
                BuildText::Label(TEXT("仅可保留起端"),TEXT("Start only"));
        return Construction.Draft().bCutStart ? BuildText::Label(TEXT("保留末端 ⇄"),TEXT("Keep end ⇄")) :
            BuildText::Label(TEXT("保留起端 ⇄"),TEXT("Keep start ⇄"));
    },[this]{ Construction.SwitchEnd(); });
    Add("BuildLength",Length,[this]{ return Construction.Draft().LengthCm ?
            FText::Format(INVTEXT("{0} cm"),Construction.Draft().LengthCm) : BuildText::Label(TEXT("整根"),TEXT("Full length")); },
        [this,Trim]{ Construction.SetLength(Trim() ? Construction.MaxLength() : 0.); });
    Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(270).Visibility_Lambda([Length]{ return Length() ? EVisibility::Visible : EVisibility::Collapsed; })
        [
            SNew(SSlider).Tag("BuildLengthSlider").IsFocusable(false)
            .IsEnabled_Lambda([MaxLength]{ return MaxLength() > Step; })
            .ToolTipText(BuildText::Label(TEXT("每档截短 20 cm，点击左侧长度复位"),TEXT("Trim in 20 cm steps. Click the length to reset.")))
            .Value_Lambda([this,MaxLength]{ return Construction.Draft().LengthCm ?
                float((Construction.Draft().LengthCm-Step)/FMath::Max(Step,MaxLength()-Step)) : 1.f; })
            .OnValueChanged_Lambda([this,MaxLength](float V)
            {
                Construction.SetLength(Step+FMath::GridSnap(double(V)*(MaxLength()-Step),Step));
                ClearBuildPreview();
            })
        ]
    ];
    const auto Volume = [this]{ return Construction.Draft().Frozen && Construction.Draft().Frozen->Pattern == EGHBuildPattern::Volume; };
    Add("LayersMinus",Volume,[]{ return INVTEXT("−"); },[this]{ Construction.AdjustLayers(-1); });
    Add("LayersPlus",Volume,[this]{ return FText::Format(BuildText::Label(TEXT("{0} 层 +"),TEXT("{0} layers +")),Construction.Alignment.LayerCount()); },
        [this]{ Construction.AdjustLayers(1); });
    const auto Segment = [this]{ return Construction.Draft().HasSegment(); };
    Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(435).HeightOverride(53)
        .Visibility_Lambda([Segment]{ return Segment() ? EVisibility::Visible : EVisibility::Collapsed; })
        [
            SNew(SScrollBox).Orientation(Orient_Horizontal)
            + SScrollBox::Slot()[SAssignNew(SpanControls,SHorizontalBox)]
        ]
    ];
    const auto Seam = [this]{ return Construction.Draft().HasSeam(); };
    Add("BuildSeam",Seam,[this,Seam]{ return Seam() ? FText::Format(BuildText::Label(TEXT("接缝 {0} cm ↺"),TEXT("Seam {0} cm ↺")),
        Construction.Draft().Frozen->SeamsCm[Construction.Draft().Segment]) : FText::GetEmpty(); },[this]{ Construction.AdjustSeam({}); });
    Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(220).Visibility_Lambda([Seam]{ return Seam() ? EVisibility::Visible : EVisibility::Collapsed; })
        [
            SNew(SSlider).Tag("BuildSeamSlider").IsFocusable(false)
            .ToolTipText(BuildText::Label(TEXT("拖动选中段末端的接缝，点左侧数值复位"),TEXT("Drag the selected segment's end seam. Click its value to reset.")))
            .Value_Lambda([this]
            {
                const auto Range = Construction.SeamRange();
                return Range.Min < Range.Max ? float((Construction.Draft().Frozen->SeamsCm[Construction.Draft().Segment]-Range.Min)/Range.Size()) : .5f;
            })
            .IsEnabled_Lambda([this]
            {
                const auto Range = Construction.SeamRange();
                return Range.IsValid() && Range.Size() > GH::Stock::SeamMarginCm;
            })
            .OnValueChanged_Lambda([this](float V)
            {
                Construction.AdjustSeam(V);
                ClearBuildPreview();
            })
        ]
    ];
    Bar->AddSlot().AutoWidth().Padding(5,0)
    [
        SNew(SButton).Tag("BuildConfirm").ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(10,5))
        .IsFocusable(false).Text_Lambda([this]
        {
            return FText::Format(BuildText::Label(TEXT("{0} 确认"),TEXT("{0} Confirm")),Preferences->Label(EKeys::Enter));
        }).ButtonColorAndOpacity(Gold).ForegroundColor(Ink)
        .Visibility_Lambda([this]{ return Construction.Draft().Frozen ? EVisibility::Visible : EVisibility::Collapsed; })
        .IsEnabled_Lambda([this]{ return Construction.Shown().IsSet() && !Placements.Pending(); })
        .OnClicked(this,&SGHPlanetView::ConfirmStock)
    ];
    const auto Materials = SNew(SHorizontalBox).Visibility_Lambda([Segment]
    {
        return Segment() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
    });
    for (uint8 M=1; M<=GH::Stock::MaterialCount; ++M)
        Materials->AddSlot().AutoWidth().Padding(2,2)
        [
            SNew(SButton).Tag(FName(*FString::Printf(TEXT("BuildSegmentMaterial%d"),M)))
            .ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(7,5)).IsFocusable(false)
            .Text(BuildText::Material(M))
            .ButtonColorAndOpacity_Lambda([this,M,Segment]() -> FSlateColor
            {
                return Segment() && Construction.Draft().Frozen->SegmentMaterials[Construction.Draft().Segment] == M ? Gold : Ink;
            })
            .ForegroundColor_Lambda([this,M,Segment]() -> FSlateColor
            {
                return Segment() && Construction.Draft().Frozen->SegmentMaterials[Construction.Draft().Segment] == M ? Ink : Light;
            })
            .ToolTipText_Lambda([this,M]
            {
                const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                FString Labels;
                for (const auto& Def : Module::Catalog())
                    Labels += FString::Printf(TEXT("%s × %d    "),*BuildText::Shape(Def).ToString(),
                        Bag ? Bag->GetSnapshot().StockCount(M,Def.Shape) : 0);
                return FText::FromString(Labels);
            })
            .OnClicked_Lambda([this,M,Segment]
            {
                if (Segment())
                {
                    Construction.SetMaterial(M);
                    ClearBuildPreview();
                }
                return FReply::Handled().SetUserFocus(SharedThis(this));
            })
        ];
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Bar]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Materials];
}

void SGHPlanetView::RefreshSpanControls()
{
    using namespace GH::ChartStyle;
    using namespace GH::Building;
    if (!SpanControls || !Construction.Draft().Frozen) return;
    SpanControls->ClearChildren();
    for (int32 I=0; I<Construction.Draft().Frozen->SegmentMaterials.Num(); ++I)
    {
        SpanControls->AddSlot().AutoWidth().Padding(2,3)
        [
            SNew(SButton).Tag(FName(*FString::Printf(TEXT("BuildSegment%d"),I)))
            .ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(8,5)).IsFocusable(false)
            .Text_Lambda([this,I]
            {
                if (!Construction.Draft().Frozen || !Construction.Draft().Frozen->SegmentMaterials.IsValidIndex(I)) return FText::GetEmpty();
                const auto Range = GH::Stock::SegmentRange(*Construction.Draft().Frozen,Construction.Draft().SpanCm,I);
                if (!Range.IsValid()) return FText::GetEmpty();
                return FText::Format(INVTEXT("{0} · {1} {2} cm"),I+1,BuildText::Material(Construction.Draft().Frozen->SegmentMaterials[I]),Range.Size());
            })
            .ButtonColorAndOpacity_Lambda([this,I]() -> FSlateColor
            {
                return Construction.Draft().Segment != I ? Ink : Construction.Shown() ? Gold : Alert;
            })
            .ForegroundColor_Lambda([this,I]() -> FSlateColor
            {
                return Construction.Draft().Segment == I ? Ink : Construction.Shown() ? Light : Alert;
            })
            .OnClicked_Lambda([this,I]
            {
                Construction.SelectSegment(I);
                return FReply::Handled().SetUserFocus(SharedThis(this));
            })
        ];
    }
}
