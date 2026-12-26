#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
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
    TSharedRef<SWidget> FBuildAlignment::Controls(bool bStock, TFunction<FReply(EAlignmentCommand)> Align,
        TFunction<void()> Update)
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
        Add("BuildFree",[this]{ return Free() ? BuildText::Label(TEXT("自由"),TEXT("Free")) :
            BuildText::Label(TEXT("吸附"),TEXT("Snap")); },[this,Update]
        {
            bFree = !bFree;
            Update();
            return FReply::Handled();
        });
        const auto Mode = [&](EGHBuildPattern Type,FName Name,FText Title)
        {
            Add(Name,[this,Title,Type]{ return Pattern == Type ? FText::Format(INVTEXT("✓ {0}"),Title) : Title; },
                [this,Type,Update]
                {
                    Pattern = Type;
                    Layers = 1;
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

    TSharedRef<SWidget> FBuildAlignment::Toolbar(const SGHPlanetView* View, const UGHPlayerSettings* Preferences,
        TFunction<FText()> Item, TSharedRef<SWidget> Tools)
    {
        using namespace GH::ChartStyle;
        // 展开项向上生长，快捷提示和工具入口始终在底部。
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(SBox).Padding(0,0,0,5)
                .Visibility_Lambda([this]{ return bShowTools ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                [Tools]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(7,0).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                    .Text_Lambda([this,View,Item]
                    {
                        if (View->IsBuildFlying()) return BuildText::Label(TEXT("自由飞行"),TEXT("Free camera"));
                        if (View->IsBuildRotating())
                            return FText::Format(INVTEXT("{0}  ·  {1}"),Item(),
                                FText::FromString(FString::Printf(TEXT("%c  %.1f°"),TEXT("XYZ")[Axis],AngleDegrees())));
                        if (View->IsBuildLocked())
                            return FText::Format(BuildText::Label(TEXT("已锁定  {0}"),TEXT("Locked  {0}")),
                                FText::FromString(FString::Printf(TEXT("(%+d, %+d) cm"),FaceOffset.X,FaceOffset.Y)));
                        return Item();
                    })
                ]
                + SHorizontalBox::Slot().FillWidth(1.f).Padding(4,0,10,0).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",10))
                    .Text_Lambda([this,View,Preferences]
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
                        if (Pattern == EGHBuildPattern::Span)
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
                    .Text_Lambda([this]{ return bShowTools ? BuildText::Label(TEXT("收起"),TEXT("Less")) :
                        BuildText::Label(TEXT("工具"),TEXT("Tools")); })
                    .ToolTipText_Lambda([Preferences]{ return FText::Format(BuildText::Label(
                        TEXT("{0} 取消    按住 {1} 自由放置    {2} 光标 / 环视"),TEXT("{0} Cancel    Hold {1} Free    {2} Cursor / look")),
                        Preferences->Label(EKeys::RightMouseButton),Preferences->Label(EKeys::Z),Preferences->Label(EKeys::P)); })
                    .OnClicked_Lambda([this]{ bShowTools = !bShowTools; return FReply::Handled(); })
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
            Placement.Controls(true,[this](EAlignmentCommand Command){ return AlignBuild(Command); },[this]
            {
                if (Placement.Pattern == EGHBuildPattern::Span) UnlockPlacement();
                else Construction.Anchor.Reset();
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
        .Visibility_Lambda([this]{ return Construction.Frozen || ActionMode == EGHBuildAction::Place ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(SBox).Visibility_Lambda([this]{ return Construction.Frozen || (Placement.bShowTools &&
                    Placement.Pattern != EGHBuildPattern::Span) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                [BuildAdjustments()]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox).Visibility_Lambda([this]{ return Construction.Frozen ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; })
                [Placement.Toolbar(this,Preferences,[this]
                {
                    if (IsBuildRotating())
                        return FText::Format(BuildText::Label(TEXT("倾角 {0}°"),TEXT("Tilt {0}°")),
                            FText::FromString(FString::Printf(TEXT("%.1f"),Placement.TiltDegrees())));
                    if (Placement.Pattern == EGHBuildPattern::Span) return BuildText::Label(TEXT("两点连接"),TEXT("Span"));
                    if (Construction.LengthCm)
                        return FText::Format(INVTEXT("{0} · {1} cm"),BuildText::Material(PartSpec.Material),Construction.LengthCm);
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
        .ButtonColorAndOpacity_Lambda([this]() -> FSlateColor { return Construction.bSection ? Gold : Ink; })
        .ForegroundColor_Lambda([this]() -> FSlateColor { return Construction.bSection ? Ink : Light; })
        .OnClicked_Lambda([this]
        {
            Construction.bSection = !Construction.bSection;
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
    const auto Trim = [this]{ return Construction.Frozen && ActionMode == EGHBuildAction::Shorten; };
    const auto Length = [this,Trim]{ return Trim() || (!Construction.Frozen && ActionMode == EGHBuildAction::Place &&
        Placement.Pattern != EGHBuildPattern::Span); };
    const auto MaxLength = [this,Trim]{ return Trim() ? Construction.MaxCm :
        PartSpec.Shape == EGHShape::None ? 400. : Module::StockCm(PartSpec.Shape); };
    Add("BuildRetain",Trim,[this]
    {
        if (!Construction.OtherMaxCm)
            return Construction.bCutStart ? BuildText::Label(TEXT("仅可保留末端"),TEXT("End only")) :
                BuildText::Label(TEXT("仅可保留起端"),TEXT("Start only"));
        return Construction.bCutStart ? BuildText::Label(TEXT("保留末端 ⇄"),TEXT("Keep end ⇄")) :
            BuildText::Label(TEXT("保留起端 ⇄"),TEXT("Keep start ⇄"));
    },[this]{ Construction.SwitchEnd(); });
    Add("BuildLength",Length,[this]{ return Construction.LengthCm ?
            FText::Format(INVTEXT("{0} cm"),Construction.LengthCm) : BuildText::Label(TEXT("整根"),TEXT("Full length")); },
        [this,Trim]{ Construction.LengthCm = Trim() ? Construction.MaxCm : 0.; });
    Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(270).Visibility_Lambda([Length]{ return Length() ? EVisibility::Visible : EVisibility::Collapsed; })
        [
            SNew(SSlider).Tag("BuildLengthSlider").IsFocusable(false)
            .IsEnabled_Lambda([MaxLength]{ return MaxLength() > 20.; })
            .ToolTipText(BuildText::Label(TEXT("每档截短 20 cm，点击左侧长度复位"),TEXT("Trim in 20 cm steps. Click the length to reset.")))
            .Value_Lambda([this,MaxLength]{ return Construction.LengthCm ?
                float((Construction.LengthCm-20.)/FMath::Max(20.,MaxLength()-20.)) : 1.f; })
            .OnValueChanged_Lambda([this,MaxLength](float V)
            {
                Construction.LengthCm = 20.+FMath::GridSnap(double(V)*(MaxLength()-20.),20.);
                ClearBuildPreview();
            })
        ]
    ];
    const auto Volume = [this]{ return Construction.Frozen && Construction.Frozen->Pattern == EGHBuildPattern::Volume; };
    Add("LayersMinus",Volume,[]{ return INVTEXT("−"); },[this]{ Placement.Layers = FMath::Max(1,Placement.Layers-1); });
    Add("LayersPlus",Volume,[this]{ return FText::Format(BuildText::Label(TEXT("{0} 层 +"),TEXT("{0} layers +")),Placement.Layers); },
        [this]{ Placement.Layers = FMath::Min(GH::Building::Construction::MaxSide,Placement.Layers+1); });
    const auto Segment = [this]{ return Construction.Frozen && Construction.Frozen->SegmentMaterials.IsValidIndex(Construction.Segment); };
    Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(435).HeightOverride(53)
        .Visibility_Lambda([Segment]{ return Segment() ? EVisibility::Visible : EVisibility::Collapsed; })
        [
            SNew(SScrollBox).Orientation(Orient_Horizontal)
            + SScrollBox::Slot()[SAssignNew(SpanControls,SHorizontalBox)]
        ]
    ];
    const auto Seam = [this]{ return Construction.Frozen && Construction.Frozen->SeamsCm.IsValidIndex(Construction.Segment); };
    const auto SeamRange = [this,Seam]() -> FVector2D
    {
        if (!Seam()) return FVector2D::ZeroVector;
        const auto& Marks = Construction.Frozen->SeamsCm;
        const int32 I = Construction.Segment;
        const double A = I ? Marks[I-1] : 0.;
        const double B = Marks.IsValidIndex(I+1) ? Marks[I+1] : Construction.SpanCm;
        const double Limit = Construction.Frozen->bAutoStock ? 400. : Module::StockCm(Construction.Frozen->Spec.Shape);
        // 两点自动适配允许零头。拖动只移动当前接缝，绝不越过相邻锁定点。
        const double Low = FMath::Max(A+.01,B-Limit);
        const double High = FMath::Min(B-.01,A+Limit);
        return FVector2D(FMath::Min(Low,Marks[I]),FMath::Max(High,Marks[I]));
    };
    Add("BuildSeam",Seam,[this,Seam]{ return Seam() ? FText::Format(BuildText::Label(TEXT("接缝 {0} cm ↺"),TEXT("Seam {0} cm ↺")),
        Construction.Frozen->SeamsCm[Construction.Segment]) : FText::GetEmpty(); },[this,SeamRange]
    {
        const auto Range = SeamRange();
        Construction.Frozen->SeamsCm[Construction.Segment] = FMath::Clamp(Construction.Seams[Construction.Segment],Range.X,Range.Y);
    });
    Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(220).Visibility_Lambda([Seam]{ return Seam() ? EVisibility::Visible : EVisibility::Collapsed; })
        [
            SNew(SSlider).Tag("BuildSeamSlider").IsFocusable(false)
            .ToolTipText(BuildText::Label(TEXT("拖动选中段末端的接缝，点左侧数值复位"),TEXT("Drag the selected segment's end seam. Click its value to reset.")))
            .Value_Lambda([this,SeamRange]
            {
                const auto Range = SeamRange();
                return Range.X < Range.Y ? float((Construction.Frozen->SeamsCm[Construction.Segment]-Range.X)/(Range.Y-Range.X)) : .5f;
            })
            .IsEnabled_Lambda([SeamRange]{ const auto Range = SeamRange(); return Range.Y-Range.X > .01; })
            .OnValueChanged_Lambda([this,Seam,SeamRange](float V)
            {
                if (!Seam()) return;
                const auto Range = SeamRange();
                const double Position = FMath::Lerp(Range.X,Range.Y,double(V));
                const double Snap = FMath::GridSnap(Position,20.);
                const double Target = !Placement.Free() && FMath::Abs(Snap-Position)<=2. ? Snap : Position;
                Construction.Frozen->SeamsCm[Construction.Segment] = FMath::Clamp(Target,Range.X,Range.Y);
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
        .Visibility_Lambda([this]{ return Construction.Frozen ? EVisibility::Visible : EVisibility::Collapsed; })
        .IsEnabled_Lambda([this]{ return BuildPreview.IsSet() && !Placements.Pending(); })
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
                return Segment() && Construction.Frozen->SegmentMaterials[Construction.Segment] == M ? Gold : Ink;
            })
            .ForegroundColor_Lambda([this,M,Segment]() -> FSlateColor
            {
                return Segment() && Construction.Frozen->SegmentMaterials[Construction.Segment] == M ? Ink : Light;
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
                    Construction.Frozen->SegmentMaterials[Construction.Segment] = M;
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
    if (!SpanControls || !Construction.Frozen) return;
    SpanControls->ClearChildren();
    for (int32 I=0; I<Construction.Frozen->SegmentMaterials.Num(); ++I)
    {
        SpanControls->AddSlot().AutoWidth().Padding(2,3)
        [
            SNew(SButton).Tag(FName(*FString::Printf(TEXT("BuildSegment%d"),I)))
            .ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(8,5)).IsFocusable(false)
            .Text_Lambda([this,I]
            {
                if (!Construction.Frozen || !Construction.Frozen->SegmentMaterials.IsValidIndex(I)) return FText::GetEmpty();
                const auto& Marks = Construction.Frozen->SeamsCm;
                const double A = I ? Marks[I-1] : 0.;
                const double B = Marks.IsValidIndex(I) ? Marks[I] : Construction.SpanCm;
                return FText::Format(INVTEXT("{0} · {1} {2} cm"),I+1,BuildText::Material(Construction.Frozen->SegmentMaterials[I]),B-A);
            })
            .ButtonColorAndOpacity_Lambda([this,I]() -> FSlateColor
            {
                return Construction.Segment != I ? Ink : BuildPreview ? Gold : Alert;
            })
            .ForegroundColor_Lambda([this,I]() -> FSlateColor
            {
                return Construction.Segment == I ? Ink : BuildPreview ? Light : Alert;
            })
            .OnClicked_Lambda([this,I]
            {
                Construction.Segment = I;
                return FReply::Handled().SetUserFocus(SharedThis(this));
            })
        ];
    }
}
