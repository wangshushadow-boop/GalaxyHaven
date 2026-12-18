#include "Planet/SGHPlanetView.h"
#include "Building/GHWinch.h"
#include "Galaxy/GHChartStyle.h"
#include "Inventory/GHInventoryPanel.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

namespace
{
    using namespace GH::ChartStyle;
    enum class ESymbol { Planet, Chart, View, Pick, Fill, Drill, Base, Wall, Column, Beam, Roof, Stripes };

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
            case ESymbol::Pick:
                Line({{3,21},{16,8}},3);
                Line({{4,3},{10,3},{15,5},{19,9},{21,15},{21,19},{17,12},{12,7},{4,3}});
                break;
            case ESymbol::Fill:
                Line({{2,16},{12,21},{22,16}}); Line({{2,12},{12,17},{22,12}});
                Line({{12,2},{12,12}}); Line({{7,7},{17,7}});
                break;
            case ESymbol::Drill:
                Line({{3,21},{3,11},{5,6},{9,3},{15,3},{19,6},{21,11},{21,21}});
                Line({{7,15},{17,15},{13,11}}); Line({{17,15},{13,19}});
                break;
            case ESymbol::Base:
            case ESymbol::Roof:
                Line({{2,10},{12,5},{22,10},{12,15},{2,10},{2,14},{12,19},{22,14},{22,10}});
                if (Symbol == ESymbol::Roof) { Line({{5,16},{5,22}}); Line({{19,16},{19,22}}); }
                break;
            case ESymbol::Wall:
                Line({{3,6},{20,2},{20,18},{3,22},{3,6}}); Line({{8,5},{8,21}}); Line({{15,4},{15,19}});
                break;
            case ESymbol::Column:
                Line({{6,3},{18,3},{18,6},{6,6},{6,3}}); Line({{6,21},{18,21},{18,18},{6,18},{6,21}});
                Line({{9,6},{9,18}}); Line({{15,6},{15,18}});
                break;
            case ESymbol::Beam:
                Line({{2,7},{22,7},{22,15},{2,15},{2,7}}); Line({{6,7},{6,15}}); Line({{18,7},{18,15}});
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
    using GH::Planet::ETool;
    using GH::Building::EPart;
    const auto ToolButton = [this](auto Mode, FName Name, ESymbol Symbol, FText Label)
    {
        const auto Selected = [this, Mode]
        {
            if constexpr (std::is_same_v<decltype(Mode), ETool>) return Tool == Mode;
            else return ActionMode == EGHBuildAction::Place && Part == Mode;
        };
        constexpr bool bPart = std::is_same_v<decltype(Mode), EPart>;
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).ContentPadding(FMargin(bPart ? 4 : 15, 10)).IsFocusable(false)
            .ButtonColorAndOpacity_Lambda([Selected]() -> FSlateColor { return Selected() ? Cyan : Panel; })
            .ForegroundColor_Lambda([Selected]() -> FSlateColor { return Selected() ? Ink : Light; })
            .OnClicked_Lambda([this, Mode]
            {
                if constexpr (std::is_same_v<decltype(Mode), ETool>)
                {
                    Tool = Mode;
                    return FReply::Handled().SetUserFocus(SharedThis(this));
                }
                else return SelectPart(Mode);
            })[IconLabel(Symbol,Label,bPart ? 4.f : 9.f)];
    };
    const auto EditButton = [this](EGHBuildAction Mode, FName Name, FText Label, FLinearColor Tint)
    {
        const auto Selected = [this, Mode] { return Mode == EGHBuildAction::Line ? IsGridTool() : ActionMode == Mode; };
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(5,10))
            .IsFocusable(false).OnClicked_Lambda([this, Mode] { return SelectAction(Mode); })
            .ButtonColorAndOpacity_Lambda([Selected, Tint]() -> FSlateColor { return Selected() ? Tint : Ink; })
            .ForegroundColor_Lambda([Selected, Tint]() -> FSlateColor { return Selected() ? Ink : Tint; })
            .Text(Label);
    };
    const auto TerrainBar = SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; })
        + SHorizontalBox::Slot().AutoWidth()[ToolButton(ETool::Dig, "Dig", ESymbol::Pick, LOCTEXT("Dig","挖掘"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0)[ToolButton(ETool::Fill, "Fill", ESymbol::Fill, LOCTEXT("Fill","填充"))]
        + SHorizontalBox::Slot().AutoWidth()[ToolButton(ETool::Tunnel, "Tunnel", ESymbol::Drill, LOCTEXT("Tunnel","开凿隧道"))];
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
                const auto Item = BlockMaterial == GH::Building::Block::Wood ? GH::Inventory::Wood : GH::Inventory::Stone;
                return FText::Format(LOCTEXT("BlockStock","C {0} ×{1}"), FText::FromString(GH::Inventory::Resources[Item].Name),
                    Bag ? Bag->GetSnapshot().Quantity(Item) : 0);
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Place, "BlockPlace", LOCTEXT("BlockPlace","单放"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Line, "BlockLine", LOCTEXT("BlockLine","拉线"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Fill, "BlockFill", LOCTEXT("BlockFill","框填"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Erase, "BlockErase", LOCTEXT("BlockErase","框擦"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Replace, "BlockReplace", LOCTEXT("BlockReplace","换料"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Repair, "BlockRepair", LOCTEXT("BlockRepair","修复"))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Shoot, "BlockShoot", LOCTEXT("BlockShoot","试射"))];
    const auto BuildBar = SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding && ActionMode != EGHBuildAction::Block ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth()[ToolButton(EPart::Foundation, "Foundation", ESymbol::Base, LOCTEXT("Base","1 地基"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0)[ToolButton(EPart::Wall, "Wall", ESymbol::Wall, LOCTEXT("Wall","2 墙壁"))]
        + SHorizontalBox::Slot().AutoWidth()[ToolButton(EPart::Post, "Post", ESymbol::Column, LOCTEXT("Post","3 立柱"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0)[ToolButton(EPart::Beam, "Beam", ESymbol::Beam, LOCTEXT("Beam","4 横梁"))]
        + SHorizontalBox::Slot().AutoWidth()[ToolButton(EPart::Roof, "Roof", ESymbol::Roof, LOCTEXT("Roof","5 屋顶"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(9,0,0,0)
        [
            EditButton(EGHBuildAction::Dismantle, "Dismantle", LOCTEXT("Dismantle","6 拆除"), Alert)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            EditButton(EGHBuildAction::Cut, "CutWall", LOCTEXT("CutWall","7 切墙"), Gold)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            EditButton(EGHBuildAction::Patch, "PatchWall", LOCTEXT("PatchWall","8 补墙"), Cyan)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            EditButton(EGHBuildAction::Line, "GridWall", LOCTEXT("GridWall","9 墙格"), Cyan)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            EditButton(EGHBuildAction::Blast, "Blast", LOCTEXT("Blast","0 爆破"), Alert)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            EditButton(EGHBuildAction::Winch, "Winch", LOCTEXT("Winch","T 绞盘"), Cyan)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            EditButton(EGHBuildAction::Block, "Block", LOCTEXT("Block","G 积木"), Gold)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(5,0,0,0)
        [
            SNew(SButton).Tag(TEXT("RotateBuild")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .IsFocusable(false).ButtonColorAndOpacity(Ink)
            .ForegroundColor_Lambda([this]() -> FSlateColor { return RemovesCells() ? Gold : Cyan; })
            .IsEnabled_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                Walker.IsValid() && Walker->GetWinch().B.Id : CanRotate(); })
            .Text_Lambda([this]
            {
                if (ActionMode == EGHBuildAction::Winch)
                    return Walker.IsValid() && Walker->GetWinch().bReeling ?
                        LOCTEXT("PauseWinch","R 暂停") : LOCTEXT("ReelWinch","R 收绳");
                if (IsGridTool()) return FText::Format(LOCTEXT("GridMode","R {0}"), GridModeName());
                return Part == EPart::Foundation ? LOCTEXT("Turn","R 旋转") : LOCTEXT("Cycle","R 换位");
            })
            .OnClicked_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                ControlWinch(EGHBuildAction::Reel) : RotatePart(); })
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
    const auto Navigation = SNew(SHorizontalBox)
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
            .Text(INVTEXT("I  背包")).OnClicked(this,&SGHPlanetView::ToggleBag)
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

    const auto Dock = SNew(SBorder).BorderImage(Frame()).Padding(7)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()[TerrainBar]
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
                        .Text_Lambda([this] { return bBuilding ? LOCTEXT("Terrain","地形") : LOCTEXT("Build","建造"); })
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

    return SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,23)[Location]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,23)[Navigation]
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
            SNew(SVerticalBox).Visibility(EVisibility::SelfHitTestInvisible)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,0,0,10)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                .ColorAndOpacity_Lambda([this]() -> FSlateColor
                {
                    if (ActionMode == EGHBuildAction::Blast)
                        return BuildPreview.IsSet() ? Gold : Alert;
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
                    if (StrokeStart) return BrushHint;
                    if (ActionMode == EGHBuildAction::Blast && Walker->GetBuildReply().Action != ActionMode)
                        return BrushHint;
                    const FText Feedback = Walker->GetBrushFeedback();
                    if (ActionMode == EGHBuildAction::Winch && !Feedback.IsEmpty() && !BrushHint.IsEmpty())
                        return FText::Format(LOCTEXT("WinchNotice","{0}   ·   {1}"), Feedback, BrushHint);
                    if ((ActionMode == EGHBuildAction::Dismantle || ActionMode == EGHBuildAction::Blast) &&
                        BuildPreview.IsSet() && !Feedback.IsEmpty())
                        return FText::Format(LOCTEXT("RemovalNotice","{0}   ·   {1}"), Feedback, BrushHint);
                    return Feedback.IsEmpty() ? BrushHint : Feedback;
                })
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Fill)
            [
                SNew(SScaleBox)
                .Visibility_Lambda([this] { return bWalking ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
                .Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
                [Dock]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Orbit]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,10,0,0)
            [
                SNew(SHorizontalBox).Visibility_Lambda([this]
                { return Camera.IsValid() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SHorizontalBox).Visibility_Lambda([this]
                    { return bWalking ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    + SHorizontalBox::Slot().AutoWidth()[Hint(INVTEXT("WASD"),LOCTEXT("Move","移动"))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(18,0)[Hint(LOCTEXT("Space","空格"),LOCTEXT("Jump","跳跃"))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                    [
                        SNew(SBox).Visibility(EVisibility::HitTestInvisible)
                        [Hint(LOCTEXT("LMB","左键"),TAttribute<FText>::CreateLambda([this]
                        {
                            if (ActionMode == EGHBuildAction::Block)
                                return IsBlockDrag() ? LOCTEXT("BlockDrag","拖动施工   R 切工具   C 换材质") :
                                    LOCTEXT("BlockClick","单击   R 切工具   C 换材质");
                            if (IsGridTool()) return LOCTEXT("GridDrag","单击 / 拖动   R 切换模式");
                            if (IsWallTool()) return LOCTEXT("WallDrag","单击 / 拖动");
                            if (ActionMode == EGHBuildAction::Blast) return LOCTEXT("Detonate","引爆");
                            if (ActionMode == EGHBuildAction::Winch) return LOCTEXT("WinchPoint","选择锚点");
                            if (ActionMode == EGHBuildAction::Dismantle) return BuildPreview.IsSet() && BuildPreview->GroupId ?
                                LOCTEXT("ClearGroup","清理整组") : LOCTEXT("RemovePart","拆除");
                            return bBuilding ? LOCTEXT("Place","放置") : LOCTEXT("Edit","施工");
                        }))]
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                [
                    SNew(SBox).Visibility_Lambda([this]
                    { return bWalking ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    [Hint(LOCTEXT("LookKey","Esc / 右键"),TAttribute<FText>::CreateLambda([this]
                    { return IsMouseLook() ? LOCTEXT("Unlock","释放光标") : LOCTEXT("ResumeLook","恢复环视"); }))]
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
                + SHorizontalBox::Slot().AutoWidth()[Hint(LOCTEXT("Wheel","滚轮"),LOCTEXT("Zoom","调距"))]
            ]
        ]
        + SOverlay::Slot()
        [
            SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(Ink.CopyWithNewOpacity(.8f)).HAlign(HAlign_Center).VAlign(VAlign_Center)
            .Visibility_Lambda([this] { return bBagOpen ? EVisibility::Visible : EVisibility::Collapsed; })
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [UGHInventoryPanel::MakeInventory(Player->FindComponentByClass<UGHInventoryComponent>())]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0,10,0,0)
                [
                    SNew(SButton).Tag(TEXT("CloseMaterials")).ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                    .ContentPadding(FMargin(16,9)).ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                    .Text(INVTEXT("I / Esc   返回地表")).OnClicked(this,&SGHPlanetView::ToggleBag)
                ]
            ]
        ];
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
    if (IsMouseLook() && CurrentDistance <= 850)
    {
        const FVector2f Aim(Geo.AbsoluteToLocal(AimPoint()));
        for (const FVector2f D : {FVector2f(1,0), FVector2f(-1,0), FVector2f(0,1), FVector2f(0,-1)})
        {
            Stroke({Aim+D*3,Aim+D*10},Ink,3.f);
            Stroke({Aim+D*4,Aim+D*9},Light,1.5f);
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
