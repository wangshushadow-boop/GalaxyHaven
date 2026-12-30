#include "UI/Surface/SGHPlanetView.h"
#include "Planet/GHPlanetCatalog.h"
#include "UI/Building/GHBuildText.h"
#include "Planet/GHGunPresentation.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/GHUIStyle.h"
#include "UI/Inventory/GHFieldPack.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/SGHHotbar.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "UI/Inventory/SGHItemArt.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeTerrain.h"
#include "UI/GHUIDrawing.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Debug/GHDebug.h"
#include "Camera/CameraActor.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "UI/Settings/SGHSettingsMenu.h"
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
            using namespace GH::UIStyle;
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
            GH::UI::DrawTriangles(Out, Layer+1,
                {Vertex(Tip,Light),Vertex(Left,Accent),Vertex(Fold,Accent),
                 Vertex(Tip,FLinearColor::White),Vertex(Fold,Light),Vertex(Right,Light)},
                {0,1,2,3,4,5});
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
                Line(GH::UI::RingPoints({X,Y}, R, 32), 1.45f);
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

    TSharedRef<SWidget> Hint(TAttribute<FText> Key, const FText& ActionText)
    {
        using namespace GH::UIStyle;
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

TSharedRef<SWidget> SGHPlanetView::BuildVitals(bool bHealth)
{
    using namespace GH::UIStyle;
    // 两项绑定各自按需读本次数据，隐藏状态不取上限。
    const auto Read = [bHealth](const AGHPlanetCharacter& Character)
    {
        struct FReading { int32 Value; double Limit; };
        return FReading{bHealth ? Character.Health() : Character.Stamina(),
            GH::Debug::Read(Character.GetWorld(), bHealth ? EGHParam::HealthLimit : EGHParam::StaminaLimit)};
    };
    static const auto Style = FProgressBarStyle()
        .SetBackgroundImage(FSlateRoundedBoxBrush(Ink.CopyWithNewOpacity(.84f),5.f,Muted,1.f))
        .SetFillImage(FSlateRoundedBoxBrush(Cyan,4.f));
    return SNew(SHorizontalBox).Visibility_Lambda([this, Read] {
        const int32 Mode = int32(Preferences->Get(HUDOption::Vitals));
        if (Mode == 2 || !Walker.IsValid()) return EVisibility::Hidden;
        if (Mode == 1)
        {
            const auto Vital = Read(*Walker.Get());
            if (Vital.Value >= Vital.Limit) return EVisibility::Hidden;
        }
        return EVisibility::HitTestInvisible;
    })
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13))
            .ColorAndOpacity(Light).ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink)
            .Text(bHealth ? GH::Building::BuildText::Label(TEXT("生命"),TEXT("HP")) : GH::Building::BuildText::Label(TEXT("体力"),TEXT("STA")))
        ]
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(9,0)
        [
            SNew(SBox).WidthOverride(132).HeightOverride(12)
            [
                SNew(SProgressBar).Style(&Style).BorderPadding(FVector2D(2,2))
                .FillColorAndOpacity(FLinearColor::White)
                .Percent_Lambda([this, Read]() -> TOptional<float>
                {
                    const auto* Character = Walker.Get();
                    if (!Character) return 0.f;
                    const auto Vital = Read(*Character);
                    return FMath::Clamp(float(Vital.Value) / FMath::Max(1.f, float(Vital.Limit)), 0.f, 1.f);
                })
            ]
        ];
}

void SGHPlanetView::BuildSurfaceLayout(const FGHChartPlanet& Home,
    const TSharedRef<GH::Pack::FPackMemory>& Memory, const TSharedRef<GH::Pack::FHotbar>& Bindings)
{
    SetVisibility(EVisibility::Visible);
    SetClipping(EWidgetClipping::ClipToBounds);
    SetCursor(TAttribute<TOptional<EMouseCursor::Type>>::CreateLambda([this]() -> TOptional<EMouseCursor::Type>
    {
        if (!Camera.OnSurface()) return EMouseCursor::GrabHand;
        if (Modes.CampOpen() || (BlueprintControlsInput() && !Blueprints->Aiming())) return EMouseCursor::Default;
        if (Modes.BagOpen()) return EntryDrag().Pulling() ? EMouseCursor::None : EMouseCursor::Default;
        if (Camera.Controls.IsOrbiting() && Blueprints && Blueprints->Browsing()) return EMouseCursor::Default;
        return IsMouseLook() || Camera.Controls.IsOrbiting() ? EMouseCursor::None : EMouseCursor::Default;
    }));
    // 设置覆盖整个地表，独立于 HUD 缩放。背包、施工工具与快捷栏仍共用同一套命中坐标。
    ChildSlot
    [
        SNew(SOverlay)
        + SOverlay::Slot()[BuildHUD(Home, Memory, Bindings)]
        + SOverlay::Slot()[SAssignNew(Menu,SGHSettingsMenu,Preferences).PlanetId(Home.Id).OnResume(this,&SGHPlanetView::ResumeGame)]
    ];
}

TSharedRef<SWidget> SGHPlanetView::BuildHUD(const FGHChartPlanet& Home,
    const TSharedRef<GH::Pack::FPackMemory>& Memory, const TSharedRef<GH::Pack::FHotbar>& Bindings)
{
    using namespace GH::UIStyle;
    PointerIcon = SNew(SFlightPointer,Cyan);
    LinkIcon = SNew(SFlightPointer,Gold);
    const auto BuildBar = BuildPartBar();
    const auto Tools = BuildConstructionBar();
    ConstructionBar = Tools;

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
                    .Text(FText::FromString(FString::Printf(TEXT("%s    /    %s %d m"), *Home.Id, GH::Building::BuildText::English() ? TEXT("Diameter") : TEXT("直径"), Home.DiameterM)))
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(12,0,0,0)
            [SNew(SFlightIcon, ESymbol::Stripes, 21.f)]
        ];
    const auto Navigation = SNew(SHorizontalBox).Cursor(EMouseCursor::Default)
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("ResumeLook")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(14,10))
            .Visibility_Lambda([this] { return Camera.OnSurface() && !IsMouseLook() && !Modes.PanelOpen() && !UsingBuildView() ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ForegroundColor(Ink).ButtonColorAndOpacity(Cyan)
            .Text_Lambda([] { return GH::Building::BuildText::Label(TEXT("恢复环视"),TEXT("Look")); })
            .OnClicked_Lambda([this] { return MouseLook(true); })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag("OpenBuild").ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(12,10))
            .Visibility_Lambda([this] { return Camera.OnSurface() && bNetworkPlayer && Walker.IsValid() &&
                GH::Planet::CanBuild(*Walker->GetWorld()) ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .Text_Lambda([this]
            {
                return FText::Format(BlueprintActive() && !Blueprints->Quick() ?
                    GH::Building::BuildText::Label(TEXT("{0}  关闭"),TEXT("{0}  Close")) :
                    GH::Building::BuildText::Label(TEXT("{0}  建造"),TEXT("{0}  Build")),Preferences->Label(EKeys::B));
            })
            .OnClicked(this,&SGHPlanetView::ToggleConstruction)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("OpenMaterials")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(12,10))
            .Visibility_Lambda([this] { return Camera.OnSurface() ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .Text_Lambda([this]
            {
                return FText::Format(GH::Building::BuildText::Label(TEXT("{0}  背包"),TEXT("{0}  Bag")),Preferences->Label(EKeys::Tab));
            })
            .OnClicked(this,&SGHPlanetView::ToggleBag,GH::Pack::EPage::Resume)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)
        [
            SNew(SButton).Tag(TEXT("Land")).IsFocusable(false).ButtonStyle(Button()).ContentPadding(FMargin(14,10))
            .IsEnabled_Lambda([this] { return Camera.Actor() != nullptr; })
            .ForegroundColor(Light).ButtonColorAndOpacity(Panel).OnClicked(this,&SGHPlanetView::ToggleLanding)
            [
                IconLabel(ESymbol::View, TAttribute<FText>::CreateLambda([this]
                {
                    if (Camera.OnSurface()) return GH::Building::BuildText::Label(TEXT("全景"),TEXT("Orbit"));
                    return Walker.IsValid() ? GH::Building::BuildText::Label(TEXT("继续行走"),TEXT("Walk")) : GH::Building::BuildText::Label(TEXT("降落地表"),TEXT("Land"));
                }))
            ]
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("LeaveHome")).IsFocusable(false).ButtonStyle(Button()).ContentPadding(FMargin(14,10))
            .ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .IsEnabled_Lambda([this] { return !Modes.PanelOpen() && !BlueprintControlsInput() && !EntryDrag().Pressed(); })
            .OnClicked(this,&SGHPlanetView::LeaveHome)[IconLabel(ESymbol::Chart, GH::Building::BuildText::Label(TEXT("星图"),TEXT("Map")))]
        ];

    Navigation->SetVisibility(TAttribute<EVisibility>::CreateLambda([this] { return BlueprintControlsInput() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; }));
    NavigationBar = Navigation;
    const auto Dock = SNew(SBorder).BorderImage(Frame()).Padding(7)[BuildBar];
    EditingBar = Dock;
    const auto Orbit = SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return !Camera.OnSurface() && Camera.Actor() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("LandmarkView")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(20,11))
            .Text_Lambda([this] { return Terrain && !Terrain->Landmarks().Mouth.IsZero() ?
                LOCTEXT("Cave","近看铜矿洞") : LOCTEXT("Plaza","近看服务广场"); })
            .ForegroundColor(Ink).ButtonColorAndOpacity(Cyan)
            .OnClicked_Lambda([this]
            {
                Camera.FocusLandmark();
                return FReply::Handled();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(7,0,0,0)
        [
            SNew(SButton).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(20,11))
            .Text(LOCTEXT("Reset","重置视角")).ForegroundColor(Light).ButtonColorAndOpacity(Panel)
            .OnClicked_Lambda([this]
            {
                Camera.ResetOrbit();
                return FReply::Handled();
            })
        ];

    const auto Pack = SNew(GH::Pack::SFieldPack, Player->FindComponentByClass<UGHInventoryComponent>(), Memory, Preferences)
        .Surface(SharedThis(this)).Bindings(Bindings)
        .OnClose(this,&SGHPlanetView::ToggleBag,GH::Pack::EPage::Resume)
        .OnUse(this,&SGHPlanetView::UseEntry,false,TOptional<FGHPartSpec>{});
    PackWidget = Pack;
    Hotbar = SNew(GH::Pack::SHotbar, Bindings, Pack)
        .Visibility_Lambda([Bindings] { return Bindings->IsHidden() ? EVisibility::Hidden : EVisibility::Visible; })
        .OnUse(this,&SGHPlanetView::UseHotbar);
    const auto Catalog = SAssignNew(Blueprints, GH::Building::SBlueprintPanel, this)
        .Player(Player).Preferences(Preferences).Hotbar(Hotbar).Placements(&Placements).Focus(&BuildFocus);
    Hotbar->SetColorAndOpacity(TAttribute<FLinearColor>::CreateLambda([this] {
        return FLinearColor::White.CopyWithNewOpacity(Preferences->Get(HUDOption::BarAlpha));
    }));
    const auto BarWidth = [this] { return float(.63 * Preferences->Get(HUDOption::BarSize)); };
    const auto SideWidth = [BarWidth] { return (1.f-BarWidth())*.5f; };
    const auto BarVisibility = [this] {
        return ShowsHotbar()
            ? (IsMouseLook() || EntryDrag().Pressed() ? EVisibility::HitTestInvisible : EVisibility::SelfHitTestInvisible)
            : EVisibility::Collapsed;
    };
    const auto Surface = SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,23)[Location]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,23)[Navigation]
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(26,93)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[BuildCampShortcut()]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,6,0,0)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Cyan)
                .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible)
                .Text(this,&SGHPlanetView::ResourceGuide)
            ]
        ]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(26,126)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Cyan)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this] {
                FString Stats;
                if (Preferences->On(HUDOption::FPS)) Stats = FString::Printf(TEXT("%.0f FPS"),SmoothedFPS);
                if (Preferences->On(HUDOption::Ping) && Player.IsValid())
                    if (const auto* State = Player->GetPlayerState<APlayerState>())
                        Stats += FString::Printf(TEXT("    %.0f ms"),State->GetPingInMilliseconds());
                return FText::FromString(Stats);
            })
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,144)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).ColorAndOpacity(Cyan)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this]
            {
                if (!Preferences->On(HUDOption::Names) || !Camera.OnSurface() || !Camera.Active() || Menu->Active() ||
                    Modes.PanelOpen() || Modes.Building() || BlueprintControlsInput()) return FText::GetEmpty();
                const auto* Candidate = Pickup.Selected<AGHGroundItem>();
                if (!Candidate || Candidate->Contents.Count <= 0) return FText::GetEmpty();
                const FText Name = Candidate->Contents.Item() == GH::Pack::EEntry::Stock ?
                    GH::Pack::FBinding::Stock(Candidate->StockMaterial, Candidate->StockShape).Name() :
                    GH::Pack::Label(Candidate->Contents.Item());
                return FText::Format(INVTEXT("{2}{0} × {1}"), Name,
                    FText::AsNumber(Candidate->Contents.Count), Preferences->Hint(INVTEXT("F   拾取 ")));
            })
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0,114)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).ColorAndOpacity(Gold)
            .ShadowOffset(FVector2D(1,1)).ShadowColorAndOpacity(Ink).Text_Lambda([this]{return Preferences->Hint(INVTEXT("E   打开私人箱子"));})
            .Visibility_Lambda([this]
            {
                auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                return Camera.OnSurface() && !Modes.BagOpen() && Bag && Bag->ChestOption().Available() ?
                    EVisibility::HitTestInvisible : EVisibility::Collapsed;
            })
        ]
        // 专项操作与手持提示共用右上区域，给地表下半部的墙脚和施工起点留出空间。
        + SOverlay::Slot().VAlign(VAlign_Top).Padding(26,76,26,0)
        [
            SNew(SHorizontalBox)
            .Visibility_Lambda([this] { return Camera.OnSurface() && Modes.Building() && !Modes.BagOpen() && !BlueprintActive() ?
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
            .Visibility_Lambda([this] { return Camera.OnSurface() && !Modes.Building() && !Modes.BagOpen() && !BlueprintControlsInput() ?
                EVisibility::HitTestInvisible : EVisibility::Collapsed; })
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(GH::Pack::SItemArt,TAttribute<GH::Pack::EEntry>::CreateLambda([this] { return HeldEntry(); }),31.f)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12)).ColorAndOpacity(Light)
                    .Text_Lambda([this] { return HeldItemLabel(); })]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10)).ColorAndOpacity(Cyan)
                    .Text_Lambda([this]
                    {
                        if (!Preferences->On(HUDOption::Hints)) return FText::GetEmpty();
                        return Preferences->Hint(HeldItemHint());
                    })]
            ]
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",16)).ColorAndOpacity(Cyan)
            .Visibility(EVisibility::HitTestInvisible)
            .Text_Lambda([this] { return SurfaceStatus(); })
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
                    SNew(SVerticalBox).Visibility_Lambda([this] { return Modes.BagOpen() || BlueprintControlsInput() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; })
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,0,0,10)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                        .ColorAndOpacity_Lambda([this]() -> FSlateColor { return BuildFeedbackColor(); })
                        .Visibility(EVisibility::HitTestInvisible).ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1))
                        .WrapTextAt_Lambda([this]
                        {
                            return float(GetCachedGeometry().GetLocalSize().X * .90 / Preferences->Get(HUDOption::Scale));
                        }).Justification(ETextJustify::Center)
                        .Text_Lambda([this] { return BuildFeedback(); })
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(18,0,18,4)
                    [
                        SNew(SScaleBox).HAlign(HAlign_Center).Stretch(EStretch::ScaleToFitX)
                        .Visibility_Lambda([this]
                        {
                            if (!Camera.OnSurface() || !Modes.Building() || Modes.CampOpen() ||
                                (Modes.Action() != EGHBuildAction::Place && Modes.Action() != EGHBuildAction::Shorten && Modes.Action() != EGHBuildAction::Dismantle))
                                return EVisibility::Collapsed;
                            return IsMouseLook() || Construction.Draft().Stroke ? EVisibility::HitTestInvisible : EVisibility::SelfHitTestInvisible;
                        })
                        // SScaleBox 会跳过已折叠子项的布局预处理。保持直接子项可见，让工具栏切回放置时能重新求值。
                        .StretchDirection(EStretchDirection::DownOnly)
                        [SNew(SBox).Visibility(EVisibility::SelfHitTestInvisible)[Tools]]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Orbit]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,10,0,0)
                    [
                        SNew(SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
                        .Visibility_Lambda([this] { return Camera.Actor() && !Camera.OnSurface() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                        [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,18,0)
                        [Hint(TAttribute<FText>::CreateLambda([this] {
                            return FText::Format(LOCTEXT("Drag","{0}拖动"),Preferences->Label(EKeys::LeftMouseButton));
                        }),LOCTEXT("Turn","转向"))]
                        + SHorizontalBox::Slot().AutoWidth()
                        [Hint(LOCTEXT("Wheel","滚轮"),LOCTEXT("Zoom","调距"))]
                        ]
                    ]
                ]
                + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom)
                    .Padding(18,0,0,96)
                [
                    Blueprints->HandBadge([this] { return Camera.OnSurface() && !Modes.PanelOpen() && (Blueprints->Quick() || Modes.Placing()); })
                ]
                + SOverlay::Slot()
                [
                    SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                    .BorderBackgroundColor(Ink.CopyWithNewOpacity(.09f)).Padding(8,40,16,0)
                    .Visibility_Lambda([this] { return Modes.BagOpen() && !EntryDrag().Pulling() ? EVisibility::Visible : EVisibility::Collapsed; })
                    [Pack]
                ]
            ]
            + SVerticalBox::Slot().FillHeight(.13f)
            [
                SNew(SHorizontalBox).Visibility_Lambda(BarVisibility)
                + SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(SideWidth))
                [
                    SNew(SBox).Padding(16,0,12,0)
                    [
                        SNew(SScaleBox).HAlign(HAlign_Left).VAlign(VAlign_Center).Stretch(EStretch::ScaleToFit)
                        [
                            SNew(SVerticalBox)
                            + SVerticalBox::Slot().AutoHeight().Padding(0,4)[BuildVitals(true)]
                            + SVerticalBox::Slot().AutoHeight().Padding(0,4)[BuildVitals(false)]
                        ]
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(BarWidth))
                [
                    SNew(SScaleBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
                    .Stretch(EStretch::ScaleToFit)[Hotbar.ToSharedRef()]
                ]
                + SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(SideWidth))[SNullWidget::NullWidget]
            ]
            + SVerticalBox::Slot().FillHeight(.04f).HAlign(HAlign_Center).Padding(0,0,0,2)
            [
                SNew(SScaleBox).Visibility_Lambda(BarVisibility).VAlign(VAlign_Center)
                .Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
                [Hotbar->ToggleButton()]
            ]
        ]
        + SOverlay::Slot()[Pack->DragLayer()]
        + SOverlay::Slot()[BuildCampPanel()]
        + SOverlay::Slot()[Catalog]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(20,0,20,132)
        [
            SNew(SBorder).BorderImage(Frame()).Padding(16,8)
            .Visibility_Lambda([this] { return EntryDrag().Pulling() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                .AutoWrapText(true).Justification(ETextJustify::Center)
                .Text_Lambda([this] { return FText::Format(GH::Building::BuildText::Label(TEXT("{0}  ·  {1} 取消"),
                    TEXT("{0}  ·  {1} Cancel")),BrushHint,Preferences->ChordLabel(EKeys::RightMouseButton)); })
            ]
        ];
    return SNew(SDPIScaler).DPIScale_Lambda([this]
    {
        return float(Preferences->Get(HUDOption::Scale));
    })[Surface];
}

void SGHPlanetView::DrawInstruments(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::UIStyle;
    const FVector2f Size(Geo.GetLocalSize());
    auto Fade = [](float Y, float Alpha)
    {
        return FSlateGradientStop(FVector2f(0,Y), Ink.CopyWithNewOpacity(Alpha));
    };
    if (!Camera.Actor())
    {
        FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::None, Ink);
        return;
    }
    FSlateDrawElement::MakeGradient(Out, Layer, Geo.ToPaintGeometry(),
        {Fade(0,.84f), Fade(133,0), Fade(Size.Y-180,0), Fade(Size.Y,.88f)}, Orient_Horizontal);
    if (!Camera.OnSurface() || !Walker.IsValid()) return;

    const auto Stroke = [&](TArray<FVector2f> P, FLinearColor Color, float Width)
    {
        FSlateDrawElement::MakeLines(Out, Layer+1, Geo.ToPaintGeometry(), MoveTemp(P), ESlateDrawEffect::None, Color, true, Width);
    };
    if (BlueprintActive() && Blueprints->Selecting())
    {
        const FVector2f A(LocalPointer(PointerInput.PressPoint)), B(LocalPointer(LastPoint));
        Stroke({A,FVector2f(B.X,A.Y),B,FVector2f(A.X,B.Y),A},Cyan,1.5f);
    }
    const bool bRanged = HasAimWeapon();
    const bool bReticle = IsMouseLook() && (bRanged || (HasTerrainTool() && !BrushInput.Target()));
    // 命中回执与发射共用瞄准点。自由光标下保留指针，只短暂绘制命中提示。
    const bool bBlockShot = UsingBlockGun();
    const float Flash = bBlockShot ? BlockGun.Flash() : RangedFlash > 0 ? RangedFlash/RangedFlashDuration : 0.f;
    if (Flash > 0 && HasRangedAimPoint())
    {
        const FVector2f Aim(LocalPointer(AimPoint()));
        const auto Color = (bBlockShot ? Gold : FLinearColor::White).CopyWithNewOpacity(Flash);
        for (const FVector2f D : {FVector2f(1,1),FVector2f(1,-1),FVector2f(-1,1),FVector2f(-1,-1)})
            Stroke({Aim+D*4,Aim+D*10},Color,2.f);
    }
    if (bReticle)
    {
        const FVector2f Aim(LocalPointer(AimPoint()));
        const int32 Style = int32(Preferences->Get(HUDOption::Reticle));
        const float Scale = Preferences->Get(HUDOption::Size);
        const int32 Color = int32(Preferences->Get(HUDOption::Tint));
        const auto Tint = bOutsideBowSeat ? Alert : RangedTarget.IsValid() ? Gold : Color ? GH::Options::Swatch(Color) :
            bRanged ? FLinearColor::White : Light;
        // 中心留空隙观察落点，举枪时等比例收拢，深色衬边保证亮背景上的对比度。
        const float Spread = GH::Planet::GunRecoil(*Walker).Spread * (1.f-.35f*float(Camera.AimWeight()));
        const float Gap = Scale*(bRanged ? FMath::Lerp(7.f,4.5f,float(Camera.AimWeight()))+Spread : 4.f);
        const float End = Gap + Scale*(bRanged ? 6.f : 5.f);
        const auto Accent = bRanged && !Color && !bOutsideBowSeat && !RangedTarget.IsValid() ? Cyan : Tint;
        if (Style==2 || (Style==1 && Spread>.1f))
        {
            auto Circle = GH::UI::RingPoints(Aim, Gap + Scale*2.f, 32);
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
    const FVector& ViewHeading = Camera.Forward();
    const float Bearing = FMath::UnwindDegrees(float(FMath::RadiansToDegrees(
        FMath::Atan2(ViewHeading.Dot(Up.Cross(North)), ViewHeading.Dot(North)))));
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
