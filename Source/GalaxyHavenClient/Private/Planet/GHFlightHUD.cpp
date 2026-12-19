#include "Planet/SGHPlanetView.h"
#include "Building/SGHBlueprintPanel.h"
#include "Building/GHWinch.h"
#include "Galaxy/GHChartStyle.h"
#include "Inventory/GHFieldPack.h"
#include "Inventory/SGHItemArt.h"
#include "Building/GHBlockMaterial.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Debug/GHDebug.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

namespace
{
    enum class ESymbol { Planet, Chart, View, Stripes };

    // 在 24 格画布上画线，随 Slate 布局统一缩放。图标使用按钮的前景色。
    class SFlightIcon : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SFlightIcon) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, ESymbol InSymbol, float InSize)
        {
            Symbol = InSymbol;
            Size = InSize;
            SetVisibility(EVisibility::HitTestInvisible);
        }
        virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Size, Size); }
        virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
                              int32 Layer, const FWidgetStyle& Style, bool) const override
        {
            const auto Line = [&](TArray<FVector2f> Points, float Width = 1.8f)
            {
                for (auto& P : Points) P *= Size / 24;
                FSlateDrawElement::MakeLines(Out, Layer, Geo.ToPaintGeometry(), MoveTemp(Points),
                    ESlateDrawEffect::None, Style.GetForegroundColor(), true, Width * Size / 24);
            };
            const auto Circle = [&](float X, float Y, float R)
            {
                TArray<FVector2f> Points;
                for (int32 I = 0; I <= 32; ++I)
                {
                    const float A = UE_TWO_PI * I / 32;
                    Points.Emplace(X + R*FMath::Cos(A), Y + R*FMath::Sin(A));
                }
                Line(MoveTemp(Points),1.45f);
            };
            switch (Symbol)
            {
            case ESymbol::Stripes:
                for (int32 I = 0; I < 3; ++I)
                {
                    const float X = 2 + 7 * I;
                    Line({{X,17},{X+6,7}},3);
                }
                break;
            case ESymbol::Planet:
                Circle(12,12,7.7f);
                Line({{5,12},{1,16},{1,18},{5,18},{13,15},{21,10},{23,7},{22,6},{18,6}},1.35f);
                Line({{7,11},{9,8},{12,7}},1.2f);
                break;
            case ESymbol::Chart:
                Line({{5,6},{12,12},{19,4}}); Line({{12,12},{7,20},{20,17},{12,12}});
                Circle(5,6,1.7f); Circle(19,4,1.6f); Circle(12,12,2); Circle(7,20,1.5f); Circle(20,17,1.5f);
                break;
            case ESymbol::View:
                Line({{2,9},{2,4},{8,4}}); Line({{16,4},{22,4},{22,9}});
                Line({{2,15},{2,20},{8,20}}); Line({{16,20},{22,20},{22,15}}); Circle(12,12,4);
                break;
            }
            return Layer;
        }
    private:
        ESymbol Symbol;
        float Size;
    };

    TSharedRef<SWidget> IconLabel(ESymbol Symbol, TAttribute<FText> Text, float Gap = 9.f)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SFlightIcon, Symbol, 22.f)]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(Gap,0,0,0)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 13)).Text(Text)
                .ColorAndOpacity(FSlateColor::UseForeground())
            ];
    }

    TSharedRef<SWidget> Hint(const FText& Key, TAttribute<FText> ActionText)
    {
        using namespace GH::ChartStyle;
        static const FSlateRoundedBoxBrush Keycap(Ink.CopyWithNewOpacity(.76f), 2.f, Muted.CopyWithNewOpacity(.45f), 1.f);
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SBorder).BorderImage(&Keycap).Padding(FMargin(7,3))
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10)).ColorAndOpacity(Light).Text(Key)]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6,0,0,0)
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",11))
                .Text(ActionText).ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1))
            ];
    }
}

TSharedRef<SWidget> SGHPlanetView::BuildHUD(const FGHChartPlanet& Home)
{
    using namespace GH::ChartStyle;
    using GH::Building::EPart;
    const auto OpeningButton = [this](EOpening Shape, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(12,6))
            .IsFocusable(false).OnClicked_Lambda([this, Shape] { return SelectOpening(Shape); })
            .ButtonColorAndOpacity_Lambda([this, Shape]() -> FSlateColor { return Opening == Shape ? Gold : Panel; })
            .ForegroundColor_Lambda([this, Shape]() -> FSlateColor { return Opening == Shape ? Ink : Light; })
            .Text(Label);
    };
    const auto Openings = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()[OpeningButton(EOpening::Door, "Door", LOCTEXT("Door","门洞"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(4,0)[OpeningButton(EOpening::Window, "Window", LOCTEXT("Window","方窗"))]
        + SHorizontalBox::Slot().AutoWidth()[OpeningButton(EOpening::Round, "Round", LOCTEXT("Round","圆窗"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(4,0)[OpeningButton(EOpening::Arch, "Arch", LOCTEXT("Arch","拱门"))]
        + SHorizontalBox::Slot().AutoWidth()[OpeningButton(EOpening::Free, "FreeCut", LOCTEXT("FreeCut","自由切割"))];

    using EBlockTool = GH::Building::Block::ETool;
    const auto BlockButton = [this](EBlockTool Mode, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,10))
            .IsFocusable(false).OnClicked_Lambda([this, Mode] { return SelectBlockTool(Mode); })
            .ButtonColorAndOpacity_Lambda([this, Mode]() -> FSlateColor { return BlockTool == Mode ? Cyan : Ink; })
            .ForegroundColor_Lambda([this, Mode]() -> FSlateColor { return BlockTool == Mode ? Ink : Light; })
            .Text(Label);
    };
    const auto BlockBar = SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding && ActionMode == EGHBuildAction::Block ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("BackToParts")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,10))
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).Text(LOCTEXT("BackToParts","G 构件"))
            .OnClicked(this,&SGHPlanetView::ToggleBlockMode)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(7,0)
        [
            SNew(SButton).Tag(TEXT("BlockMaterial")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,10))
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Gold)
            .OnClicked(this,&SGHPlanetView::SwitchBlockMaterial)
            .Text_Lambda([this]
            {
                const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                const auto Item = GH::Building::Block::Resource(BlockMaterial);
                return FText::Format(LOCTEXT("BlockStock","C {0} ×{1}"), FText::FromString(GH::Inventory::Resources[Item].Name),
                    Bag ? Bag->GetSnapshot().Quantity(Item) : 0);
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Place, "BlockPlace", LOCTEXT("BlockPlace","单放"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Line, "BlockLine", LOCTEXT("BlockLine","拉线"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Fill, "BlockFill", LOCTEXT("BlockFill","框填"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Erase, "BlockErase", LOCTEXT("BlockErase","框擦"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Replace, "BlockReplace", LOCTEXT("BlockReplace","换料"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Repair, "BlockRepair", LOCTEXT("BlockRepair","修复"))];
    const auto WallButton = [this](EGHBuildAction Mode, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ((ActionMode == EGHBuildAction::Place && Part == EPart::Wall) ||
                ActionMode == EGHBuildAction::Reinforce || ActionMode == EGHBuildAction::DoorFrame) ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan).Text(Label)
            .OnClicked_Lambda([this, Mode] { return ActionMode == Mode ? SelectPart(EPart::Wall) : SelectAction(Mode); });
    };
    const auto BuildBar = SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding && ActionMode != EGHBuildAction::Block ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
        [
            SNew(SButton).Tag(TEXT("ChooseBuildItem")).ButtonStyle(Button()).TextStyle(Action())
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).ContentPadding(FMargin(9,10))
            .Text_Lambda([this] { return FText::Format(LOCTEXT("ChooseBuildItem","{0}  ·  换件"), ActiveTool()); })
            .OnClicked(this,&SGHPlanetView::ToggleBag,GH::Pack::EPage::Building)
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("RotateBuild")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .IsFocusable(false).ButtonColorAndOpacity(Ink)
            .ForegroundColor_Lambda([this]() -> FSlateColor { return RemovesCells() ? Gold : Cyan; })
            .Visibility_Lambda([this] { return CanRotate() || ActionMode == EGHBuildAction::Winch ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                Walker.IsValid() && Walker->GetWinch().B.Id : CanRotate(); })
            .Text_Lambda([this]
            {
                if (ActionMode == EGHBuildAction::Winch)
                    return Walker.IsValid() && Walker->GetWinch().bReeling ?
                        LOCTEXT("PauseWinch","R 暂停") : LOCTEXT("ReelWinch","R 收绳");
                if (ActionMode == EGHBuildAction::StrikeJoint)
                    return JointIndex ? LOCTEXT("SwitchToA","R 切到 A") : LOCTEXT("SwitchToB","R 切到 B");
                if (ActionMode == EGHBuildAction::Cut) return LOCTEXT("NextOpening","R 换形状");
                if (IsGridTool()) return FText::Format(LOCTEXT("GridMode","R {0}"), GridModeName());
                return SlotCount(Part) ? LOCTEXT("Cycle","R 换位") : LOCTEXT("TurnBuild","R 旋转");
            })
            .OnClicked_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                ControlWinch(EGHBuildAction::Reel) : RotatePart(); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("TurnInPlace")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Place && SlotCount(Part) ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Text_Lambda([this] { return Part == EPart::Post ? INVTEXT("转向 90°") : INVTEXT("翻面"); })
            .OnClicked_Lambda([this] { return RotatePart(1,true); })
        ]
        + SHorizontalBox::Slot().AutoWidth()[WallButton(EGHBuildAction::Reinforce,"Reinforce",INVTEXT("改石墙"))]
        + SHorizontalBox::Slot().AutoWidth()[WallButton(EGHBuildAction::DoorFrame,"DoorFrame",INVTEXT("改门框"))]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("JointTool")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Dismantle || ActionMode == EGHBuildAction::StrikeJoint ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Gold)
            .Text_Lambda([this] { return ActionMode == EGHBuildAction::Dismantle ?
                LOCTEXT("SelectJoint","Y 敲击柱脚") : LOCTEXT("SelectRemoval","6 拆除"); })
            .OnClicked_Lambda([this] { return SelectAction(ActionMode == EGHBuildAction::Dismantle ?
                EGHBuildAction::StrikeJoint : EGHBuildAction::Dismantle); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("ReleaseWinch")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(5,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Winch ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return Walker.IsValid() && Walker->GetWinch().A.Id; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Alert).Text(LOCTEXT("ReleaseWinch","X 解除"))
            .OnClicked_Lambda([this] { return ControlWinch(EGHBuildAction::Release); })
        ];

    const auto Location = SNew(SBorder).BorderImage(Frame()).Padding(FMargin(13,8,20,8)).ForegroundColor(Cyan)
        .Visibility(EVisibility::HitTestInvisible)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SFlightIcon, ESymbol::Planet, 39.f)]
            + SHorizontalBox::Slot().AutoWidth().Padding(13,0,0,0)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock).Text(FText::FromString(Home.Name)).ColorAndOpacity(Light)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",16))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,2,0,0)
                [
                    SNew(STextBlock).ColorAndOpacity(Cyan).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                    .Text(FText::FromString(FString::Printf(TEXT("%s    /    直径 %d m"), *Home.Id, Home.DiameterM)))
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(12,0,0,0)
            [SNew(SFlightIcon, ESymbol::Stripes, 21.f)]
        ];
    const auto Navigation = SNew(SHorizontalBox).Cursor(EMouseCursor::Default)
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("ResumeLook")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(14,10))
            .Visibility_Lambda([this] { return bWalking && !IsMouseLook() ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ForegroundColor(Ink).ButtonColorAndOpacity(Cyan)
            .Text(LOCTEXT("ResumeLook","恢复环视"))
            .OnClicked_Lambda([this] { return MouseLook(true); })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("OpenMaterials")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(12,10))
            .Visibility_Lambda([this] { return bWalking ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .Text(INVTEXT("Tab  背包")).OnClicked(this,&SGHPlanetView::ToggleBag,GH::Pack::EPage::All)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("Land")).ButtonStyle(Button()).ContentPadding(FMargin(14,10))
            .IsEnabled_Lambda([this] { return Camera.IsValid(); })
            .ForegroundColor(Light).ButtonColorAndOpacity(Panel).OnClicked(this,&SGHPlanetView::ToggleLanding)
            [
                IconLabel(ESymbol::View, TAttribute<FText>::CreateLambda([this]
                {
                    if (bWalking) return LOCTEXT("Orbit","全景");
                    return Walker.IsValid() ? LOCTEXT("Resume","继续行走") : LOCTEXT("Land","降落地表");
                }))
            ]
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("LeaveHome")).ButtonStyle(Button()).ContentPadding(FMargin(14,10))
            .ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .OnClicked(this,&SGHPlanetView::LeaveHome)[IconLabel(ESymbol::Chart, LOCTEXT("Chart","星图"))]
        ];

    Navigation->SetVisibility(TAttribute<EVisibility>::CreateLambda([this] { return BlueprintActive() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; }));
    NavigationBar = Navigation;
    const auto Dock = SNew(SBorder).BorderImage(Frame()).Padding(7)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()[BuildBar]
            + SHorizontalBox::Slot().AutoWidth()[BlockBar]
            + SHorizontalBox::Slot().AutoWidth().Padding(7,0,0,0)
            [
                SNew(SButton).Tag(TEXT("BuildMode")).ButtonStyle(Button()).ContentPadding(FMargin(10,9))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Gold).IsFocusable(false)
                .Visibility(bNetworkPlayer ? EVisibility::Visible : EVisibility::Collapsed)
                .OnClicked(this,&SGHPlanetView::ToggleBuilding)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Gold)
                        .Padding(FMargin(6,1))
                        [SNew(STextBlock).Text(INVTEXT("B")).Font(FCoreStyle::GetDefaultFontStyle("Bold",12)).ColorAndOpacity(Ink)]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(9,0,0,0).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",13))
                        .Text(LOCTEXT("Finish","收起"))
                    ]
                ]
            ]
        ];
    const auto Orbit = SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return !bWalking && Camera.IsValid() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("CaveView")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(20,11))
            .Text(LOCTEXT("Cave","近看岩洞")).ForegroundColor(Ink).ButtonColorAndOpacity(Cyan)
            .OnClicked_Lambda([this]
            {
                Yaw = -27; Pitch = 5; Altitude = 44;
                UpdateCamera();
                return FReply::Handled();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(7,0,0,0)
        [
            SNew(SButton).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(20,11))
            .Text(LOCTEXT("Reset","重置视角")).ForegroundColor(Light).ButtonColorAndOpacity(Panel)
            .OnClicked_Lambda([this]
            {
                Yaw = -22; Pitch = 17; Altitude = 265;
                UpdateCamera();
                return FReply::Handled();
            })
        ];

    const auto Surface = SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,23)[Location]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,23)[Navigation]
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,93)[BuildCampShortcut()]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,144)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).ColorAndOpacity(Cyan)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this]
            {
                if (bBagOpen || !bWalking || !NearbyItem.IsValid() || !NearbyItem->Contents.Count) return FText::GetEmpty();
                return FText::Format(INVTEXT("F   拾取 {0} × {1}"),GH::Pack::Label(NearbyItem->Contents.Item()),
                    FText::AsNumber(NearbyItem->Contents.Count));
            })
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,114)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).ColorAndOpacity(Gold)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Text(INVTEXT("E   打开私人箱子"))
            .Visibility_Lambda([this]
            {
                auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                return bWalking && !bBagOpen && Bag && Bag->CanAccessChest() ?
                    EVisibility::HitTestInvisible : EVisibility::Collapsed;
            })
        ]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,76)
        [
            SNew(SBorder).Tag("HeldItem").BorderImage(Frame()).Padding(10,5)
            .Visibility_Lambda([this] { return bWalking && !bBuilding && !bBagOpen && !BlueprintActive() ?
                EVisibility::HitTestInvisible : EVisibility::Collapsed; })
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(GH::Pack::SItemArt,TAttribute<GH::Pack::EEntry>::CreateLambda([this] { return HeldEntry(); }),31.f)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12)).ColorAndOpacity(Light)
                    .Text_Lambda([this]
                    {
                        const FText Name = GH::Pack::Label(HeldEntry());
                        if (!HasTerrainTool()) return Name;
                        const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem()).GetValue();
                        auto Brush = Brushes[uint8(Tool)];
                        if (Walker.IsValid()) Brush.Tune(Walker->GetWorld());
                        return FText::FromString(FString::Printf(TEXT("%s   半径 %.1f m"),*Name.ToString(),Brush.RadiusM()));
                    })]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10)).ColorAndOpacity(Cyan)
                    .Text_Lambda([this]
                    {
                        using GH::Pack::EEntry;
                        switch (HeldEntry())
                        {
                        case EEntry::Dig: return INVTEXT("左键 挖掘    X 收起");
                        case EEntry::Fill: return INVTEXT("左键 填充    X 收起");
                        case EEntry::Tunnel: return INVTEXT("左键 开凿    X 收起");
                        case EEntry::Sword: return INVTEXT("左键 挥剑 / 连招    按住 蓄力    X 收起");
                        case EEntry::Bow:
                        {
                            const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                            if (!Bag || !Walker.IsValid()) return FText::GetEmpty();
                            const auto& Hands = Walker->Hands();
                            const auto& Seat = Walker->Mount();
                            const int32 Count = Bag->ArrowCount();
                            const FText Notice = Hands.BowNotice();
                            if (Hands.DrawingBow())
                                return FText::FromString(FString::Printf(TEXT("箭 %d    蓄力 %d%%    剩 %.1f 秒    %s"),
                                    Count,FMath::RoundToInt(Hands.BowCharge()*100),Hands.BowRemaining(),
                                    Notice.IsEmpty() ? TEXT("松手发射    X 收弓") : *Notice.ToString()));
                            if (!Notice.IsEmpty())
                                return FText::Format(INVTEXT("箭 {0}    {1}"),FText::AsNumber(Count),Notice);
                            if (Count && Hands.BowCooldown() > 0.)
                                return FText::FromString(FString::Printf(TEXT("箭 %d    再次开弓 %.1f 秒"),Count,Hands.BowCooldown()));
                            const TCHAR* Hint = Seat.IsMounted() && !Seat.CanHoldBow() ? TEXT("当前座位不允许骑射") :
                                bOutsideBowSeat ? TEXT("超出骑射角度") : !Count ? TEXT("箭已用完") : TEXT("右键瞄准    按住左键拉弓");
                            const int32 Cost = int32(GH::Debug::Read(Walker->GetWorld(),EGHParam::BowWood));
                            const FString Refill = Seat.IsMounted() ? TEXT("下车制箭") :
                                FString::Printf(TEXT("R 制箭（%d 木材）"),Cost);
                            return FText::FromString(FString::Printf(TEXT("箭 %d    %s    %s"),Count,Hint,*Refill));
                        }
                        case EEntry::Gun: return bShell ? INVTEXT("左键 炮击积木    R 换单发    X 收起") :
                            INVTEXT("左键 试射积木    R 换炮击    X 收起");
                        default: return INVTEXT("Tab 选择装备");
                        }
                    })]
            ]
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",16)).ColorAndOpacity(Cyan)
            .Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this]
            {
                if (bCharacterFailed) return LOCTEXT("NoCharacter","角色资源加载失败，请重新构建项目。");
                if (bLandingFailed) return LOCTEXT("NoGround","未找到安全落点，请稍后重试。");
                if (bNetworkPlayer && Scene.IsValid() && Scene->IsReady())
                {
                    const auto* State = Scene->GetWorld()->GetGameState<AGHGalaxyGameState>();
                    if (State && !State->GetHomeError().IsEmpty()) return State->GetHomeError();
                    if (!Camera.IsValid()) return LOCTEXT("AwaitPawn","地表已就绪，等待服务端分配角色…");
                }
                if (Camera.IsValid()) return FText::GetEmpty();
                return Scene.IsValid() && Scene->IsLoading() ? LOCTEXT("Loading","正在生成家园地形…")
                    : LOCTEXT("Failed","地形生成失败，请返回星图重试。");
            })
        ]
        // 让缩放框拿到视口实际宽度，窄窗口也能点击工具栏最右边的模式按钮。
        + SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Bottom).Padding(10,16)
        [
            SNew(SVerticalBox).Visibility_Lambda([this] { return bBagOpen || BlueprintActive() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; })
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,0,0,10)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                .ColorAndOpacity_Lambda([this]() -> FSlateColor
                {
                    if (ActionMode == EGHBuildAction::Blast)
                        return BuildPreview.IsSet() ? Gold : Alert;
                    if (ActionMode == EGHBuildAction::StrikeJoint)
                    {
                        if (Walker.IsValid() && Walker->GetBuildReply().Action == ActionMode &&
                            Walker->WasBrushRejected() && !Walker->GetBrushFeedback().IsEmpty()) return Alert;
                        return BuildPreview.IsSet() ? Gold : Alert;
                    }
                    if (ActionMode == EGHBuildAction::Dismantle) return Alert;
                    if (StrokeStart) return !BuildPreview ? Alert : RemovesCells() ? Gold : Cyan;
                    if (Walker.IsValid() && !Walker->GetBrushFeedback().IsEmpty())
                        return Walker->WasBrushRejected() ? Alert : Light;
                    if (ActionMode == EGHBuildAction::Winch) return Cyan;
                    return bBuilding && !BuildPreview.IsSet() ? Alert : Light;
                })
                .Visibility(EVisibility::HitTestInvisible).ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1))
                .Text_Lambda([this]
                {
                    if (!bWalking || !Walker.IsValid()) return FText::GetEmpty();
                    if (StrokeStart || bPulling) return BrushHint;
                    if ((ActionMode == EGHBuildAction::Blast || ActionMode == EGHBuildAction::StrikeJoint) &&
                        Walker->GetBuildReply().Action != ActionMode)
                        return BrushHint;
                    const FText Feedback = Walker->GetBrushFeedback();
                    if ((ActionMode == EGHBuildAction::Winch || ActionMode == EGHBuildAction::StrikeJoint ||
                         ActionMode == EGHBuildAction::Reinforce || ActionMode == EGHBuildAction::DoorFrame || IsShooting()) &&
                        !Feedback.IsEmpty() && !BrushHint.IsEmpty())
                        return FText::Format(LOCTEXT("ToolNotice","{0}   ·   {1}"), Feedback, BrushHint);
                    if ((ActionMode == EGHBuildAction::Dismantle || ActionMode == EGHBuildAction::Blast) &&
                        BuildPreview.IsSet() && !Feedback.IsEmpty())
                        return FText::Format(LOCTEXT("RemovalNotice","{0}   ·   {1}"), Feedback, BrushHint);
                    return Feedback.IsEmpty() ? BrushHint : Feedback;
                })
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(SBorder).BorderImage(Frame()).Padding(5)
                .Visibility_Lambda([this] { return bWalking && bBuilding && ActionMode == EGHBuildAction::Cut ?
                    EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                [Openings]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Fill)
            [
                SNew(SScaleBox)
                .Visibility_Lambda([this] { return bWalking && bBuilding ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                .Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
                [Dock]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Orbit]
            + SVerticalBox::Slot().AutoHeight().Padding(0,10,0,0)
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
                .Visibility_Lambda([this] { return Camera.IsValid() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SHorizontalBox).Visibility_Lambda([this]
                    { return bWalking ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    + SHorizontalBox::Slot().AutoWidth()[Hint(INVTEXT("WASD"),LOCTEXT("Move","移动"))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)[Hint(INVTEXT("Shift"),LOCTEXT("Sprint","快跑"))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)[
                        SNew(SBox).Visibility_Lambda([this] { return !bBuilding ||
                            (ActionMode == EGHBuildAction::Place && FreePlacement(Part)) ?
                            EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                        [Hint(INVTEXT("Ctrl"), TAttribute<FText>::CreateLambda([this]
                        { return bBuilding ? LOCTEXT("FreeGround","按住取消吸附") : LOCTEXT("Roll","翻滚"); }))]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)
                    [
                        SNew(SBox).Visibility_Lambda([this] { return bBuilding && ActionMode == EGHBuildAction::Block ?
                            EVisibility::Collapsed : EVisibility::HitTestInvisible; })
                        [Hint(INVTEXT("C"),LOCTEXT("Crouch","蹲/滑"))]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)[
                        Hint(LOCTEXT("RMB","右键"), TAttribute<FText>::CreateLambda([this]
                        {
                            if (HasTerrainTool() && !IsMouseLook()) return LOCTEXT("OrbitTool","按住转镜");
                            return bBuilding ? LOCTEXT("CancelBuild","取消") : LOCTEXT("Aim","瞄准");
                        }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(18,0)[Hint(LOCTEXT("Space","空格"),LOCTEXT("Jump","跳跃"))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                    [
                        SNew(SBox).Visibility_Lambda([this] { return bBuilding ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                        [Hint(LOCTEXT("LMB","左键"),TAttribute<FText>::CreateLambda([this]
                        {
                            if (ActionMode == EGHBuildAction::Block)
                                return IsBlockDrag() ? LOCTEXT("BlockDrag","拖动施工   R 切工具   C 换材质") :
                                    LOCTEXT("BlockClick","单击   R 切工具   C 换材质");
                            if (IsGridTool()) return LOCTEXT("GridDrag","单击 / 拖动   R 切换模式");
                            if (IsOpening()) return LOCTEXT("OpenShape","开洞   滚轮换形状");
                            if (IsWallTool()) return LOCTEXT("WallDrag","单击 / 拖动");
                            if (ActionMode == EGHBuildAction::StrikeJoint) return LOCTEXT("HitJoint","敲击   滚轮换接头");
                            if (ActionMode == EGHBuildAction::Blast) return LOCTEXT("Detonate","引爆");
                            if (ActionMode == EGHBuildAction::Winch) return LOCTEXT("WinchPoint","选择锚点");
                            if (ActionMode == EGHBuildAction::Dismantle) return BuildPreview.IsSet() && BuildPreview->GroupId ?
                                LOCTEXT("ClearGroup","清理整组") : LOCTEXT("RemovePart","拆除");
                            if (SlotCount(Part)) return LOCTEXT("RepeatSlot","滚轮换位   Shift + 滚轮转向");
                            if (bBuilding && CanRotate()) return LOCTEXT("PlaceRepeat","按住连放   滚轮旋转");
                            return LOCTEXT("Place","放置");
                        }))]
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                [
                    SNew(SBox).Visibility_Lambda([this]
                    { return bWalking ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    [Hint(INVTEXT("Esc"),TAttribute<FText>::CreateLambda([this]
                    {
                        return IsMouseLook() ? LOCTEXT("Unlock","释放光标") : LOCTEXT("ResumeLook","恢复环视");
                    }))]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                [
                    SNew(SBox).Visibility_Lambda([this]
                    { return bWalking ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    [Hint(INVTEXT("V / Home"),LOCTEXT("FarNear","整星 / 地表"))]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                [
                    SNew(SBox).Visibility_Lambda([this]
                    { return bWalking ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
                    [Hint(LOCTEXT("Drag","左键拖动"),LOCTEXT("Turn","转向"))]
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SBox).Visibility_Lambda([this] { return bBuilding ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
                    [Hint(LOCTEXT("Wheel","滚轮"),LOCTEXT("Zoom","调距"))]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)
                [
                    SNew(SBox).Visibility_Lambda([this] { return HasTerrainTool() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    [Hint(LOCTEXT("BrushWheel","Shift + 滚轮"),LOCTEXT("BrushSize","半径"))]
                ]
                ]
            ]
        ]
        + SOverlay::Slot()
        [
            SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(Ink.CopyWithNewOpacity(.38f)).Padding(0)
            .Visibility_Lambda([this] { return bBagOpen && !bPulling ? EVisibility::Visible : EVisibility::Collapsed; })
            [GH::Pack::MakePack(Player->FindComponentByClass<UGHInventoryComponent>(), this)]
        ]
        + SOverlay::Slot()[BuildCampPanel()]
        + SOverlay::Slot()[SAssignNew(Blueprints, GH::Building::SBlueprintPanel, this)]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,28)
        [
            SNew(SBorder).BorderImage(Frame()).Padding(16,8)
            .Visibility_Lambda([this] { return bPulling ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                .Text_Lambda([this] { return FText::Format(LOCTEXT("DropHint","{0}     ·     右键取消"),BrushHint); })
            ]
        ];
    if (!GH::Debug::Enabled()) return Surface;
    return SNew(SDPIScaler).DPIScale_Lambda([this]
    {
        return Player.IsValid() ? float(GH::Debug::Read(Player->GetWorld(), EGHParam::HudScale)) : 1.f;
    })[Surface];
}

void SGHPlanetView::DrawInstruments(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::ChartStyle;
    const FVector2f Size(Geo.GetLocalSize());
    auto Fade = [](float Y, float Alpha)
    {
        return FSlateGradientStop(FVector2f(0,Y), Ink.CopyWithNewOpacity(Alpha));
    };
    if (!Camera.IsValid())
    {
        FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::None, Ink);
        return;
    }
    FSlateDrawElement::MakeGradient(Out, Layer, Geo.ToPaintGeometry(),
        {Fade(0,.84f), Fade(133,0), Fade(Size.Y-180,0), Fade(Size.Y,.88f)}, Orient_Horizontal);
    if (!bWalking || !Walker.IsValid()) return;

    // 将地理北极投影到脚下的切平面，角度按顺时针增加。
    const auto Up = Walker->GetActorUpVector();
    const FVector North = FVector::VectorPlaneProject(FVector::UpVector, Up).GetSafeNormal();
    if (North.IsNearlyZero()) return;
    const float Bearing = FMath::UnwindDegrees(float(FMath::RadiansToDegrees(
        FMath::Atan2(Heading.Dot(Up.Cross(North)), Heading.Dot(North)))));
    const float Center = Size.X * .5f;
    const auto Stroke = [&](TArray<FVector2f> P, FLinearColor Color, float Width)
    {
        FSlateDrawElement::MakeLines(Out, Layer+1, Geo.ToPaintGeometry(), MoveTemp(P), ESlateDrawEffect::None, Color, true, Width);
    };
    if (StrokeStart && ActionMode != EGHBuildAction::Fill && ActionMode != EGHBuildAction::Erase &&
        (ActionMode != EGHBuildAction::Block || BlockTool == GH::Building::Block::ETool::Line))
    {
        const FVector2f Start(Geo.AbsoluteToLocal(PressPoint)), End(Geo.AbsoluteToLocal(LastPoint));
        if ((End - Start).SizeSquared() > 16)
        {
            Stroke({Start,End}, Ink, 3.f);
            Stroke({Start,End}, !BuildPreview ? Alert : RemovesCells() ? Gold : Cyan, 1.5f);
        }
    }
    // 仅在收到服务端的试射成功回执后，短暂点亮准星四角。
    if (HitFlash > 0 && !bBagOpen)
    {
        const FVector2f Aim(Geo.AbsoluteToLocal(AimPoint()));
        const float Alpha = HitFlash / .16f;
        for (const FVector2f D : {FVector2f(1,1), FVector2f(-1,1), FVector2f(-1,-1), FVector2f(1,-1)})
            Stroke({Aim+D*5,Aim+D*(13.f - 3.f*Alpha)}, Gold.CopyWithNewOpacity(Alpha), 2.5f);
    }
    if (IsMouseLook() && !BrushHit && (HasTerrainTool() || Walker->HeldItem() == EGHHeldItem::Bow || CurrentDistance <= 850))
    {
        const FVector2f Aim(Geo.AbsoluteToLocal(AimPoint()));
        // 目标高亮只代表准星预览，白色斜角只来自服务端实际造成伤害的箭。
        if (ArrowFlash > 0 && Walker->HeldItem() == EGHHeldItem::Bow)
        {
            const float Duration = float(GH::Debug::Read(Walker->GetWorld(),EGHParam::BowHitMs)*.001);
            const float Alpha = FMath::Min(1.f,ArrowFlash/Duration);
            for (const FVector2f D : {FVector2f(1,1),FVector2f(1,-1),FVector2f(-1,1),FVector2f(-1,-1)})
                Stroke({Aim+D*4,Aim+D*10},FLinearColor::White.CopyWithNewOpacity(Alpha),2.f);
        }
        const auto Tint = bOutsideBowSeat ? Alert : BowTarget.IsValid() ? Gold : bAiming ? Cyan : Light;
        for (const FVector2f D : {FVector2f(1,0), FVector2f(-1,0), FVector2f(0,1), FVector2f(0,-1)})
        {
            Stroke({Aim+D*3,Aim+D*10},Ink,3.f);
            Stroke({Aim+D*4,Aim+D*9},Tint,1.5f);
        }
    }
    const TCHAR* Directions[] = {TEXT("N"),TEXT("NE"),TEXT("E"),TEXT("SE"),TEXT("S"),TEXT("SW"),TEXT("W"),TEXT("NW")};
    const int32 First = FMath::FloorToInt(Bearing/5);
    for (int32 I = First-11; I <= First+11; ++I)
    {
        const float Offset = (I*5-Bearing)*3.8f;
        const float Alpha = 1 - FMath::SmoothStep(128.f,204.f,FMath::Abs(Offset));
        if (Alpha <= 0) continue;
        const float X = Center + Offset;
        const int32 Step = (I+72)%72;
        const bool Major = Step%9 == 0;
        const auto Color = (Major ? Cyan : Light).CopyWithNewOpacity(Alpha);
        Stroke({{X,47},{X,Major ? 35.f : Step%3 == 0 ? 39.f : 43.f}},Color,Major ? 2.f : 1.f);
        if (!Major) continue;
        const int32 Index = Step/9;
        const FVector2f Pos(X - (Index%2 ? 10.f : 5.f),14);
        FSlateDrawElement::MakeText(Out,Layer+1,Geo.ToPaintGeometry(FVector2f(30,20),FSlateLayoutTransform(Pos)),
            FString(Directions[Index]),FCoreStyle::GetDefaultFontStyle("Bold",11),ESlateDrawEffect::None,Color);
    }
    Stroke({{Center-5,55},{Center,50},{Center+5,55}},Gold,2.5f);
    const auto Degrees = FString::Printf(TEXT("%03d°"),(FMath::RoundToInt(Bearing)+360)%360);
    FSlateDrawElement::MakeText(Out,Layer+2,Geo.ToPaintGeometry(FVector2f(46,24),FSlateLayoutTransform(FVector2f(Center-17,57))),
        Degrees,FCoreStyle::GetDefaultFontStyle("Bold",12),ESlateDrawEffect::None,Gold);
}

#undef LOCTEXT_NAMESPACE
