#include "Planet/SGHPlanetView.h"
#include "Planet/GHGunRecoil.h"
#include "Building/SGHBlueprintPanel.h"
#include "Building/GHWinch.h"
#include "Galaxy/GHChartStyle.h"
#include "Inventory/GHFieldPack.h"
#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Inventory/SGHItemArt.h"
#include "Building/GHBlockMaterial.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Debug/GHDebug.h"
#include "Camera/CameraActor.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

using HUDOption = GH::Options::EId;

namespace
{
    // Slate 把软件光标中心放在点击位置。让箭尖对齐该点，两侧分别绘制亮面和色面。
    class SFlightPointer : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SFlightPointer) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, FLinearColor InAccent) { Accent = InAccent; }
        virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(52,52); }
        virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
            int32 Layer, const FWidgetStyle&, bool) const override
        {
            using namespace GH::ChartStyle;
            const FVector2f Size(Geo.GetLocalSize());
            const FVector2f Tip = Size * .5f;
            const FVector2f Left = Tip + FVector2f(3,21), Fold = Tip + FVector2f(9,14), Right = Tip + FVector2f(19,13);
            FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),{Tip,Left,Fold,Right,Tip},
                ESlateDrawEffect::None,Ink,true,3.5f);
            const auto Vertex = [&](FVector2f Point, FLinearColor Color)
            {
                return FSlateVertex::Make<ESlateVertexRounding::Disabled>(Geo.GetAccumulatedRenderTransform(),
                    Point,FVector2f(.5f,.5f),Color.ToFColorSRGB());
            };
            const auto& White = *FCoreStyle::Get().GetBrush("WhiteBrush");
            const auto Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(White,Size,1.f);
            FSlateDrawElement::MakeCustomVerts(Out,Layer+1,Handle,
                {Vertex(Tip,Light),Vertex(Left,Accent),Vertex(Fold,Accent),
                 Vertex(Tip,FLinearColor::White),Vertex(Fold,Light),Vertex(Right,Light)},
                {0,1,2,3,4,5},nullptr,0,0);
            return Layer+1;
        }
    private:
        FLinearColor Accent;
    };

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

TOptional<TSharedRef<SWidget>> SGHPlanetView::OnMapCursor(const FCursorReply& Reply) const
{
    if (Reply.GetCursorType() == EMouseCursor::Default) return PointerIcon.ToSharedRef();
    if (Reply.GetCursorType() == EMouseCursor::Hand) return LinkIcon.ToSharedRef();
    return SCompoundWidget::OnMapCursor(Reply);
}

TSharedRef<SWidget> SGHPlanetView::BuildHUD(const FGHChartPlanet& Home, TSharedPtr<GH::Pack::FHotbar> Bindings)
{
    using namespace GH::ChartStyle;
    PointerIcon = SNew(SFlightPointer,Cyan);
    LinkIcon = SNew(SFlightPointer,Gold);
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
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).Text_Lambda([this]{return Preferences->Hint(INVTEXT("G 构件"),true);})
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
                return FText::Format(LOCTEXT("BlockStock","{2} {0} ×{1}"), FText::FromString(GH::Inventory::MaterialName(Item)),
                    Bag ? Bag->GetSnapshot().Quantity(Item) : 0,Preferences->Label(EKeys::C));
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
                FText Action;
                if (ActionMode == EGHBuildAction::Winch)
                    Action = Walker.IsValid() && Walker->GetWinch().bReeling ? INVTEXT("暂停") : INVTEXT("收绳");
                else if (ActionMode == EGHBuildAction::StrikeJoint)
                    Action = JointIndex ? INVTEXT("切到 A") : INVTEXT("切到 B");
                else if (ActionMode == EGHBuildAction::Cut) Action = INVTEXT("换形状");
                else if (IsGridTool()) Action = GridModeName();
                else if ((Part == EPart::Wall || Part == EPart::Foundation) && Walker.IsValid())
                    Action = FText::Format(INVTEXT("转 {0}°"), TurnStep(Part));
                else Action = SlotCount(Part) ? INVTEXT("换位") : INVTEXT("旋转");
                return FText::Format(INVTEXT("{0} {1}"),Preferences->Label(EKeys::R),Action);
            })
            .OnClicked_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                ControlWinch(EGHBuildAction::Reel) : RotatePart(); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("TurnInPlace")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Place && Part != EPart::Wall && SlotCount(Part) ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Text_Lambda([this] { return Part == EPart::Post && Walker.IsValid() ?
                FText::Format(INVTEXT("转向 {0}°"), TurnStep(Part)) : INVTEXT("翻面"); })
            .OnClicked_Lambda([this] { return RotatePart(1,true); })
        ]
        + SHorizontalBox::Slot().AutoWidth()[WallButton(EGHBuildAction::Reinforce,"Reinforce",INVTEXT("改石墙"))]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("WallMaterial")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this]
            {
                const auto* Catalog = ActionMode == EGHBuildAction::Reinforce ? WallOptions() : nullptr;
                return Catalog && Catalog->Entries.Num() > 1 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Gold)
            .Text_Lambda([this]
            {
                const auto* Catalog = WallOptions();
                const auto* Entry = Catalog ? Catalog->Find(WallDefinitionId) : nullptr;
                return Entry ? FText::Format(INVTEXT("换料 · {0}"), FText::FromString(Entry->Label)) : INVTEXT("换料");
            })
            .OnClicked_Lambda([this]
            {
                const auto* Catalog = WallOptions();
                if (Catalog && Catalog->Entries.Num() > 1)
                {
                    const auto& Entries = Catalog->Entries;
                    const int32 Current = Entries.IndexOfByPredicate([this](const FGHWallDefinition& Entry)
                        { return Entry.Id == WallDefinitionId; });
                    WallDefinitionId = Entries[(Current + 1) % Entries.Num()].Id;
                    ClearBuildPreview();
                }
                return FReply::Handled();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()[WallButton(EGHBuildAction::DoorFrame,"DoorFrame",INVTEXT("改门框"))]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("JointTool")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Dismantle || ActionMode == EGHBuildAction::StrikeJoint ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Gold)
            .Text_Lambda([this] { return ActionMode == EGHBuildAction::Dismantle ?
                Preferences->Hint(INVTEXT("Y 敲击柱脚"),true) : LOCTEXT("SelectRemoval","拆除"); })
            .OnClicked_Lambda([this] { return SelectAction(ActionMode == EGHBuildAction::Dismantle ?
                EGHBuildAction::StrikeJoint : EGHBuildAction::Dismantle); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("ReleaseWinch")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(5,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Winch ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return Walker.IsValid() && Walker->GetWinch().A.Id; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Alert).Text_Lambda([this]{return Preferences->Hint(INVTEXT("X 解除"),true);})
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
            .Visibility_Lambda([this] { return bWalking && !IsMouseLook() && !bBagOpen ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ForegroundColor(Ink).ButtonColorAndOpacity(Cyan)
            .Text(LOCTEXT("ResumeLook","恢复环视"))
            .OnClicked_Lambda([this] { return MouseLook(true); })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("OpenMaterials")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(12,10))
            .Visibility_Lambda([this] { return bWalking ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .Text_Lambda([this]{return FText::Format(INVTEXT("{0}  背包"),Preferences->Label(EKeys::Tab));}).OnClicked(this,&SGHPlanetView::ToggleBag,GH::Pack::EPage::Resume)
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
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SBox).Padding(8,0)
                .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Cut ?
                    EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                [Openings]
            ]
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
                        [SNew(STextBlock).Text_Lambda([this]{return Preferences->Label(EKeys::B);}).Font(FCoreStyle::GetDefaultFontStyle("Bold",12)).ColorAndOpacity(Ink)]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(9,0,0,0).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",13))
                        .Text(INVTEXT("选件"))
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

    const auto Pack = SNew(GH::Pack::SFieldPack,Player->FindComponentByClass<UGHInventoryComponent>(),this);
    if (!Bindings) Bindings = MakeShared<GH::Pack::FHotbar>();
    Hotbar = SNew(GH::Pack::SHotbar,Bindings.ToSharedRef(),Pack)
        .Preferences(Preferences).OnUse(this,&SGHPlanetView::UseHotbar);
    Hotbar->SetColorAndOpacity(TAttribute<FLinearColor>::CreateLambda([this] {
        return FLinearColor::White.CopyWithNewOpacity(Preferences->Get(HUDOption::BarAlpha));
    }));
    const auto BarWidth = [this] { return float(.63 * Preferences->Get(HUDOption::BarSize)); };
    const auto SideWidth = [BarWidth] { return (1.f-BarWidth())*.5f; };
    const auto Vitals = [this](bool bHealth)
    {
        static const auto Style = FProgressBarStyle()
            .SetBackgroundImage(FSlateRoundedBoxBrush(Ink.CopyWithNewOpacity(.84f),5.f,Muted,1.f))
            .SetFillImage(FSlateRoundedBoxBrush(Cyan,4.f));
        return SNew(SHorizontalBox).Visibility_Lambda([this,bHealth] {
            const int32 Mode = int32(Preferences->Get(HUDOption::Vitals));
            if (Mode==2 || !Walker.IsValid()) return EVisibility::Hidden;
            if (Mode==1 && (bHealth ? Walker->Health() : Walker->Stamina()) >=
                GH::Debug::Read(Walker->GetWorld(),bHealth ? EGHParam::HealthLimit : EGHParam::StaminaLimit))
                return EVisibility::Hidden;
            return EVisibility::HitTestInvisible;
        })
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13))
                .ColorAndOpacity(Light).ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink)
                .Text(bHealth ? INVTEXT("生命") : INVTEXT("体力"))
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(9,0)
            [
                SNew(SBox).WidthOverride(132).HeightOverride(12)
                [
                    SNew(SProgressBar).Style(&Style).BorderPadding(FVector2D(2,2))
                    .FillColorAndOpacity(FLinearColor::White)
                    .Percent_Lambda([this,bHealth]() -> TOptional<float>
                    {
                        if (!Walker.IsValid()) return 0.f;
                        const float Limit = GH::Debug::Read(Walker->GetWorld(),
                            bHealth ? EGHParam::HealthLimit : EGHParam::StaminaLimit);
                        const float Value = bHealth ? Walker->Health() : Walker->Stamina();
                        return FMath::Clamp(Value / FMath::Max(1.f,Limit),0.f,1.f);
                    })
                ]
            ];
    };
    const auto BarVisibility = [this] {
        return bNetworkPlayer && bWalking && Walker.IsValid() && !bCampOpen && !BlueprintActive()
            ? (IsMouseLook() || PressedEntry ? EVisibility::HitTestInvisible : EVisibility::SelfHitTestInvisible)
            : EVisibility::Collapsed;
    };
    const auto Surface = SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,23)[Location]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,23)[Navigation]
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,93)[BuildCampShortcut()]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,126)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Cyan)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this] {
                FString Stats;
                if (Preferences->On(HUDOption::FPS)) Stats = FString::Printf(TEXT("%.0f FPS"),SmoothedFPS);
                if (Preferences->On(HUDOption::Ping) && Player.IsValid() && Player->GetPlayerState<APlayerState>())
                    Stats += FString::Printf(TEXT("    %.0f ms"),Player->GetPlayerState<APlayerState>()->GetPingInMilliseconds());
                return FText::FromString(Stats);
            })
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,144)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).ColorAndOpacity(Cyan)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this]
            {
                if (!Preferences->On(HUDOption::Names) || bBagOpen || !bWalking || !NearbyItem.IsValid() || !NearbyItem->Contents.Count) return FText::GetEmpty();
                return FText::Format(INVTEXT("{2}{0} × {1}"),GH::Pack::Label(NearbyItem->Contents.Item()),
                    FText::AsNumber(NearbyItem->Contents.Count),Preferences->Hint(INVTEXT("F   拾取 ")));
            })
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,114)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).ColorAndOpacity(Gold)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Text_Lambda([this]{return Preferences->Hint(INVTEXT("E   打开私人箱子"));})
            .Visibility_Lambda([this]
            {
                auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                return bWalking && !bBagOpen && Bag && Bag->CanAccessChest() ?
                    EVisibility::HitTestInvisible : EVisibility::Collapsed;
            })
        ]
        // 专项操作与手持提示共用右上区域，给地表下半部的墙脚和施工起点留出空间。
        + SOverlay::Slot().VAlign(VAlign_Top).Padding(26,76,26,0)
        [
            SNew(SHorizontalBox)
            .Visibility_Lambda([this] { return bWalking && bBuilding && !bBagOpen && !BlueprintActive() ?
                EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
            + SHorizontalBox::Slot().FillWidth(.28f)[SNullWidget::NullWidget]
            + SHorizontalBox::Slot().FillWidth(.72f)
            [
                SNew(SScaleBox).HAlign(HAlign_Right).Stretch(EStretch::ScaleToFitX)
                .StretchDirection(EStretchDirection::DownOnly)[Dock]
            ]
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
                        const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem(),DrillMode).GetValue();
                        auto Brush = Brushes[uint8(Tool)];
                        if (Walker.IsValid()) Brush.Tune(Walker->GetWorld());
                        if (Walker->HeldItem() == EGHHeldItem::Drill)
                            return FText::FromString(FString::Printf(TEXT("钻机 · %s   半径 %.1f m"),
                                Tool == GH::Planet::ETool::Dig ? TEXT("普通挖掘") : TEXT("隧道钻进"), Brush.RadiusM()));
                        return FText::FromString(FString::Printf(TEXT("%s   半径 %.1f m"),*Name.ToString(),Brush.RadiusM()));
                    })]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10)).ColorAndOpacity(Cyan)
                    .Text_Lambda([this]
                    {
                        if (!Preferences->On(HUDOption::Hints)) return FText::GetEmpty();
                        const auto ToolHint = [this]() -> FText
                        {
                            using GH::Pack::EEntry;
                            if (bNetworkPlayer && IsMouseLook() && Walker.IsValid() &&
                                GH::Planet::CanMelee(Walker->HeldItem()) && !Walker->Mount().IsMounted())
                            {
                                if (FPlatformTime::Seconds() < MeleeNoticeUntil) return MeleeNotice;
                                const auto View = Walker->Actions().View();
                                const auto& Move = View.Frame;
                                if (Move.Motion == EGHMotion::Guard && Move.bSword)
                                    return INVTEXT("正面防御中    松开右键收剑    Ctrl 翻滚");
                                if (Move.Motion == EGHMotion::Strike && Move.Combo < GH::Melee::LightSteps(Move.bSword) &&
                                    View.AgeMs >= Move.ComboOpenMs && View.AgeMs < Move.ComboCloseMs && !Move.QueuedId)
                                    return INVTEXT("现在轻点左键接招");
                                if (LockedTarget.IsValid())
                                    return Walker->HeldItem() == EGHHeldItem::Sword ?
                                        INVTEXT("右键防御    Q 切换目标    Esc 解除锁定") :
                                        INVTEXT("左键连击    Q 切换目标    Esc 解除锁定");
                                if (Walker->HeldItem() == EGHHeldItem::Empty)
                                    return INVTEXT("左键攻击    Q 索敌    Tab 选择装备");
                            }
                            if (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Sword)
                                return INVTEXT("左键攻击    右键防御    Q 索敌    X 收起");
                            if (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Firearm)
                            {
                                const auto& Gun = Walker->Hands();
                                const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                                const bool bAmmo = Bag && Bag->AmmoCount() > 0;
                                const TCHAR* Hint = Gun.Reloading() ? TEXT("换弹中") : !Gun.Rounds() ?
                                    (bAmmo ? TEXT("准备换弹") : TEXT("弹药耗尽")) :
                                    (bAmmo ? TEXT("左键开火    右键瞄准    R 换弹    X 收起") : TEXT("无备弹    X 收起"));
                                return FText::FromString(FString::Printf(TEXT("%d / %d    %s"),Gun.Rounds(),Gun.MagazineSize(),Hint));
                            }
                            switch (HeldEntry())
                            {
                            case EEntry::Fill: return INVTEXT("左键 填充    X 收起");
                            case EEntry::Tunnel: return INVTEXT("左键 施工    R 切换模式    X 收起");
                            case EEntry::Bow:
                            {
                                const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                                if (!Bag || !Walker.IsValid()) return FText::GetEmpty();
                                const auto& Hands = Walker->Hands();
                                const auto& Seat = Walker->Mount();
                                const int32 Count = Bag->ArrowCount();
                                const FText Notice = Hands.BowNotice();
                                if (QueuedBow && Count)
                                    return FText::FromString(FString::Printf(TEXT("箭 %d    %s"),Count,
                                        QueuedBow->Request ? TEXT("拉弓中") : TEXT("准备下一箭")));
                                if (Hands.DrawingBow())
                                    return FText::FromString(FString::Printf(TEXT("箭 %d    蓄力 %d%%    剩 %.1f 秒    %s"),
                                        Count,FMath::RoundToInt(Hands.BowCharge()*100),Hands.BowRemaining(),
                                        Notice.IsEmpty() ? TEXT("松手发射    X 收弓") : *Notice.ToString()));
                                if (!Notice.IsEmpty())
                                    return FText::Format(INVTEXT("箭 {0}    {1}"),FText::AsNumber(Count),Notice);
                                if (Count && Hands.BowCooldown() > 0.)
                                    return FText::FromString(FString::Printf(TEXT("箭 %d    再次开弓 %.1f 秒"),Count,Hands.BowCooldown()));
                                const TCHAR* Hint = Seat.IsMounted() && !Seat.CanHoldBow() ? TEXT("当前座位不允许骑射") :
                                    bOutsideBowSeat ? TEXT("超出骑射角度") : !Count ? TEXT("箭已用完") :
                                    LockedTarget.IsValid() ? TEXT("Q 切换    Esc 解除    左键拉弓") :
                                    !IsMouseLook() ? TEXT("按住左键拉弓    松开发射") :
                                    Seat.IsMounted() ? TEXT("按住左键拉弓    右键瞄准") : TEXT("左键拉弓    右键瞄准    Q 索敌");
                                const int32 Cost = int32(GH::Debug::Read(Walker->GetWorld(),EGHParam::BowWood));
                                const FString Refill = Seat.IsMounted() ? TEXT("下车制箭") :
                                    FString::Printf(TEXT("R 制箭（%d %s）"), Cost, *GH::Pack::Label(EEntry::Wood).ToString());
                                return FText::FromString(FString::Printf(TEXT("箭 %d    %s    %s"),Count,Hint,*Refill));
                            }
                            case EEntry::Gun: return bShell ? INVTEXT("左键 炮击积木    R 换单发    X 收起") :
                                INVTEXT("左键 试射积木    R 换炮击    X 收起");
                            default: return INVTEXT("Tab 选择装备");
                            }
                        };
                        return Preferences->Hint(ToolHint());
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
        // 工具的上下文按钮、背包和快捷栏各有自己的空间，开包时不会改变底栏几何。
        + SOverlay::Slot()
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().FillHeight(.83f)
            [
                SNew(SOverlay)
                + SOverlay::Slot().VAlign(VAlign_Bottom).Padding(10,8)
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
                            if (ConfirmTarget && FPlatformTime::Seconds() <= ConfirmUntil)
                                return INVTEXT("再次点击确认拆除");
                            const bool bRejected = Walker->WasBrushRejected() && !Walker->GetBrushFeedback().IsEmpty();
                            const bool bFailure = bBuilding && (bRejected || (!BuildPreview && Walker->GetBrushFeedback().IsEmpty()));
                            if (bFailure && !Preferences->On(HUDOption::Errors)) return FText::GetEmpty();
                            const FText Tip = Preferences->Hint(BrushHint, bFailure);
                            if (StrokeStart || bPulling) return Tip;
                            if ((ActionMode == EGHBuildAction::Blast || ActionMode == EGHBuildAction::StrikeJoint) &&
                                Walker->GetBuildReply().Action != ActionMode)
                                return Tip;
                            const FText Feedback = Walker->GetBrushFeedback();
                            if ((ActionMode == EGHBuildAction::Winch || ActionMode == EGHBuildAction::StrikeJoint ||
                                 ActionMode == EGHBuildAction::Reinforce || ActionMode == EGHBuildAction::DoorFrame || IsShooting()) &&
                                !Feedback.IsEmpty() && !Tip.IsEmpty())
                                return FText::Format(LOCTEXT("ToolNotice","{0}   ·   {1}"), Feedback, Tip);
                            if ((ActionMode == EGHBuildAction::Dismantle || ActionMode == EGHBuildAction::Blast) &&
                                BuildPreview.IsSet() && !Feedback.IsEmpty() && !Tip.IsEmpty())
                                return FText::Format(LOCTEXT("RemovalNotice","{0}   ·   {1}"), Feedback, Tip);
                            return Feedback.IsEmpty() ? Tip : Feedback;
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Orbit]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,10,0,0)
                    [
                        SNew(SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
                        .Visibility_Lambda([this] { return Camera.IsValid() && !bWalking ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                        [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                        [Hint(LOCTEXT("Drag","左键拖动"),LOCTEXT("Turn","转向"))]
                        + SHorizontalBox::Slot().AutoWidth()
                        [Hint(LOCTEXT("Wheel","滚轮"),LOCTEXT("Zoom","调距"))]
                        ]
                    ]
                ]
                + SOverlay::Slot()
                [
                    SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                    .BorderBackgroundColor(Ink.CopyWithNewOpacity(.09f)).Padding(8,40,16,0)
                    .Visibility_Lambda([this] { return bBagOpen && !bPulling ? EVisibility::Visible : EVisibility::Collapsed; })
                    [Pack]
                ]
            ]
            + SVerticalBox::Slot().FillHeight(.13f)
            [
                SNew(SHorizontalBox).Visibility_Lambda(BarVisibility)
                + SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(SideWidth)).Padding(16,0,12,0)
                [
                    SNew(SScaleBox).HAlign(HAlign_Left).VAlign(VAlign_Center).Stretch(EStretch::ScaleToFit)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0,4)[Vitals(true)]
                        + SVerticalBox::Slot().AutoHeight().Padding(0,4)[Vitals(false)]
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(BarWidth))
                [
                    SNew(SScaleBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
                    .Stretch(EStretch::ScaleToFit)[Hotbar.ToSharedRef()]
                ]
                + SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(SideWidth))[SNullWidget::NullWidget]
            ]
            + SVerticalBox::Slot().FillHeight(.04f)[SNew(SSpacer).Visibility_Lambda(BarVisibility)]
        ]
        + SOverlay::Slot()[Pack->DragLayer()]
        + SOverlay::Slot()[BuildCampPanel()]
        + SOverlay::Slot()[SAssignNew(Blueprints, GH::Building::SBlueprintPanel, this)]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0,100,0,0)
        [
            SNew(SBorder).BorderImage(Frame()).Padding(16,8)
            .Visibility_Lambda([this] { return bPulling ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                .Text_Lambda([this] { return FText::Format(LOCTEXT("DropHint","{0}     ·     右键取消"),BrushHint); })
            ]
        ];
    return SNew(SDPIScaler).DPIScale_Lambda([this]
    {
        return float(Preferences->Get(HUDOption::Scale));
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

    const auto Stroke = [&](TArray<FVector2f> P, FLinearColor Color, float Width)
    {
        FSlateDrawElement::MakeLines(Out, Layer+1, Geo.ToPaintGeometry(), MoveTemp(P), ESlateDrawEffect::None, Color, true, Width);
    };
    if (StrokeStart && ActionMode != EGHBuildAction::Fill && ActionMode != EGHBuildAction::Erase &&
        (ActionMode != EGHBuildAction::Block || BlockTool == GH::Building::Block::ETool::Line))
    {
        const FVector2f Start(LocalPointer(PressPoint)), End(LocalPointer(LastPoint));
        if ((End - Start).SizeSquared() > 16)
        {
            Stroke({Start,End}, Ink, 3.f);
            Stroke({Start,End}, !BuildPreview ? Alert : RemovesCells() ? Gold : Cyan, 1.5f);
        }
    }
    // 仅在收到服务端的试射成功回执后，短暂点亮准星四角。
    if (HitFlash > 0 && IsShooting())
    {
        const FVector2f Aim(LocalPointer(AimPoint()));
        const float Alpha = HitFlash / .16f;
        for (const FVector2f D : {FVector2f(1,1), FVector2f(-1,1), FVector2f(-1,-1), FVector2f(1,-1)})
            Stroke({Aim+D*5,Aim+D*(13.f - 3.f*Alpha)}, Gold.CopyWithNewOpacity(Alpha), 2.5f);
    }
    const bool bRanged = HasAimWeapon();
    const bool bWorkPointer = HasTerrainTool() || ((bBuilding || BlueprintActive()) && CurrentDistance <= 850);
    if (!BrushHit && IsMouseLook() && (bRanged || bWorkPointer))
    {
        const FVector2f Aim(LocalPointer(AimPoint()));
        // 目标高亮是准星预览，白色斜角来自服务端确认的远程命中。
        if (RangedFlash > 0 && GH::Planet::IsRanged(Walker->HeldItem()))
        {
            const float Alpha = RangedFlash/RangedFlashDuration;
            for (const FVector2f D : {FVector2f(1,1),FVector2f(1,-1),FVector2f(-1,1),FVector2f(-1,-1)})
                Stroke({Aim+D*4,Aim+D*10},FLinearColor::White.CopyWithNewOpacity(Alpha),2.f);
        }
        const int32 Style = int32(Preferences->Get(HUDOption::Reticle));
        const float Scale = Preferences->Get(HUDOption::Size);
        const int32 Color = int32(Preferences->Get(HUDOption::Tint));
        const auto Tint = bOutsideBowSeat ? Alert : BowTarget.IsValid() ? Gold : Color ? GH::Options::Swatch(Color) :
            bRanged ? FLinearColor::White : Light;
        // 中心留空隙观察落点，举枪时等比例收拢，深色衬边保证亮背景上的对比度。
        const float Spread = GH::Planet::GunRecoil(Walker->Hands()).Spread * (1.f-.35f*float(AimAlpha));
        const float Gap = Scale*(bRanged ? FMath::Lerp(7.f,4.5f,float(AimAlpha))+Spread : 4.f);
        const float End = Gap + Scale*(bRanged ? 6.f : 5.f);
        const auto Accent = bRanged && !Color && !bOutsideBowSeat && !BowTarget.IsValid() ? Cyan : Tint;
        if (Style==2 || (Style==1 && Spread>.1f))
        {
            TArray<FVector2f> Circle;
            for (int32 I=0; I<=32; ++I)
            {
                const float Angle=I*UE_PI/16.f;
                Circle.Add(Aim+FVector2f(FMath::Cos(Angle),FMath::Sin(Angle))*(Gap+Scale*2.f));
            }
            Stroke(Circle,Ink,3.5f*Scale);
            Stroke(MoveTemp(Circle),Tint,1.5f*Scale);
        }
        if (Style==0) for (const FVector2f D : {FVector2f(1,0), FVector2f(-1,0), FVector2f(0,1), FVector2f(0,-1)})
        {
            if (bRanged && D.Y > 0)
            {
                const FVector2f Tip = Aim+D*(End-Scale);
                const FVector2f Wing(3.f*Scale,-3.f*Scale);
                TArray<FVector2f> Chevron{Tip+Wing,Tip,Tip+FVector2f(-Wing.X,Wing.Y)};
                Stroke(Chevron,Ink,3.5f*Scale);
                Stroke(MoveTemp(Chevron),Accent,1.65f*Scale);
                continue;
            }
            Stroke({Aim+D*(Gap-Scale),Aim+D*(End+Scale)},Ink,3.5f*Scale);
            Stroke({Aim+D*Gap,Aim+D*End},Tint,1.65f*Scale);
        }
        if ((Style==0 && bRanged) || Style==1)
        {
            static const FSlateRoundedBoxBrush Dot(FLinearColor::White,3.f,Ink,1.f);
            const float Radius = (Style==1 ? 3.f : 2.5f)*Scale;
            FSlateDrawElement::MakeBox(Out,Layer+2,Geo.ToPaintGeometry(FVector2f(2*Radius,2*Radius),
                FSlateLayoutTransform(Aim-FVector2f(Radius,Radius))),&Dot,ESlateDrawEffect::None,Tint);
        }
    }

    // 将地理北极投影到脚下的切平面，角度按顺时针增加。
    const auto Up = Walker->GetActorUpVector();
    const FVector North = FVector::VectorPlaneProject(FVector::UpVector, Up).GetSafeNormal();
    if (North.IsNearlyZero()) return;
    const float Bearing = FMath::UnwindDegrees(float(FMath::RadiansToDegrees(
        FMath::Atan2(Heading.Dot(Up.Cross(North)), Heading.Dot(North)))));
    const float Center = Size.X * .5f;
    const TCHAR* Directions[] = {TEXT("N"),TEXT("NE"),TEXT("E"),TEXT("SE"),TEXT("S"),TEXT("SW"),TEXT("W"),TEXT("NW")};
    // 自由光标时右上多一个按钮。按实际可用宽度缩短刻度，避免压住方位文字。
    const auto Nav = NavigationBar.Pin();
    const float Room = Nav ? float(LocalPointer(Nav->GetCachedGeometry().LocalToAbsolute(FVector2D::ZeroVector)).X) - Center : Center;
    const float Scale = FMath::Clamp((Room - 15.f) / 204.f,.25f,1.f);
    const int32 First = FMath::FloorToInt(Bearing/5);
    for (int32 I = First-11; I <= First+11; ++I)
    {
        const float Offset = (I*5-Bearing)*3.8f;
        const float Alpha = 1 - FMath::SmoothStep(128.f,204.f,FMath::Abs(Offset));
        if (Alpha <= 0) continue;
        const float X = Center + Offset * Scale;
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
