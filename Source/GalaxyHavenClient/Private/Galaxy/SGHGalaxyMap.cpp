#include "Galaxy/SGHGalaxyMap.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/SGHGalaxyCanvas.h"
#include "Galaxy/GHChartStyle.h"
#include "UI/SGHMovableWindow.h"
#include "Widgets/SOverlay.h"
#include "Planet/SGHPlanetView.h"
#include "Planet/GHResourceRoutes.h"
#include "Inventory/GHHotbar.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "GHGalaxyMap"

namespace
{
    TSharedRef<STextBlock> Caption(const FString& Value, int32 Size, FLinearColor Color, bool bBold = false)
    {
        return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(Color)
            .Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size));
    }
}

void SGHGalaxyMap::Construct(const FArguments&, APlayerController* Controller)
{
    Player = Controller;
    ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Center)
    [
        SNew(STextBlock).Text(LOCTEXT("Sync", "正在接收公共星图…"))
    ];
}

void SGHGalaxyMap::Tick(const FGeometry&, double, float)
{
    using namespace GH::ChartStyle;
    // 本地控制器可能早于 GameState 和首个网络快照就绪。
    if (!Player.IsValid() || Canvas.IsValid()) return;
    const auto* State = Player->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return;
    if (State->GetChart().bFailed || !State->Home().Error().IsEmpty())
    {
        ChildSlot[SNew(STextBlock).Text(State->Home().Error().IsEmpty() ? LOCTEXT("Error", "星图或地表生成失败，请检查服务端种子和模板配置。") : State->Home().Error())];
        Player.Reset();
        return;
    }
    // 星图可能比玩法规则先到。等生成描述校验通过后再创建一次完整画布。
    const auto& Home = State->Home().Planet();
    if (!Home) return;
    auto Chart = State->GetChart();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven chart ready: seed=%u planets=%d"), Chart.Seed, Chart.Planets.Num());
    // 资源星已在公共星图中，只有家园需要补入独立星位。
    if (Home->bHome) Chart.Planets.Add(*Home);
    SAssignNew(Canvas, SGHGalaxyCanvas, Chart).OnSelectionChanged(this, &SGHGalaxyMap::UpdateDetails);
    ChildSlot.HAlign(HAlign_Fill).VAlign(VAlign_Fill)
    [
        SNew(SOverlay)
        + SOverlay::Slot().Padding(0,0,316,0)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().FillHeight(1)[Canvas.ToSharedRef()]
            + SVerticalBox::Slot().AutoHeight().Padding(16, 8)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)
                [
                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",11)).Text(LOCTEXT("Controls", "滚轮缩放     左键拖动     点击选星"))
                    .AutoWrapText(true).ColorAndOpacity(Muted)
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0)
                [
                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12)).ColorAndOpacity(Cyan).Text_Lambda([Weak = Canvas.ToWeakPtr()]
                    {
                        const auto Map = Weak.Pin();
                        return Map ? FText::FromString(FString::Printf(TEXT("%d%%"), Map->ZoomPercent())) : FText::GetEmpty();
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(14, 9))
                    .Text(FText::FromString(Home->Name)).ForegroundColor(FLinearColor::White)
                    .ButtonColorAndOpacity(Panel)
                    .OnClicked(Canvas.ToSharedRef(), &SGHGalaxyCanvas::SelectHome)
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
                [
                    SNew(SButton).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(14, 9)).Text(LOCTEXT("Fit", "重置视图"))
                    .ButtonColorAndOpacity(Panel).ForegroundColor(FLinearColor::White)
                    .OnClicked(Canvas.ToSharedRef(), &SGHGalaxyCanvas::ResetView)
                ]
            ]
        ]
        + SOverlay::Slot()
        [
            SNew(SGHMovableWindow,nullptr,NAME_None).Anchor(FVector2D(1,.5)).VerticalSlack(48).TitleHeight(49)
            [
            SNew(SBox).WidthOverride(302).HeightOverride(500)
            [
                SNew(SBorder).BorderImage(Frame()).Padding(FMargin(22, 18))
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SBox).Tag(TEXT("PlanetTitle")).Cursor(EMouseCursor::CardinalCross).HeightOverride(30)
                        [Caption(FString::Printf(TEXT("星球详情     /     种子 %u"), Chart.Seed), 11, Cyan,true)]
                    ]
                    + SVerticalBox::Slot().FillHeight(1)
                    [
                        SNew(SScrollBox)
                        + SScrollBox::Slot()[SAssignNew(Details, SBox)]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
                    [
                        SNew(SButton).ButtonStyle(Button()).TextStyle(Action()).HAlign(HAlign_Center).ContentPadding(FMargin(10, 12))
                        .Tag(TEXT("EnterHome"))
                        .Visibility_Lambda([Weak = Canvas.ToWeakPtr()]
                        {
                            auto Map = Weak.Pin();
                            return Map && Map->IsActiveSelected() ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                        .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                        .Text(FText::Format(LOCTEXT("Visit", "进入{0}"), FText::FromString(Home->Name)))
                        .OnClicked(this, &SGHGalaxyMap::EnterHome)
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
                    [
                        SNew(SButton).ButtonStyle(Button()).TextStyle(Action()).HAlign(HAlign_Center).ContentPadding(FMargin(10, 12))
                        .ButtonColorAndOpacity(Panel).ForegroundColor(FLinearColor::White)
                        .Text(LOCTEXT("Focus", "定位选中星球"))
                        .OnClicked(Canvas.ToSharedRef(), &SGHGalaxyCanvas::CenterSelection)
                    ]
                ]
            ]
            ]
        ]
    ];
    Canvas->SelectHome();
    VisitHome(true);
}

FReply SGHGalaxyMap::EnterHome()
{
    VisitHome(Player.IsValid() && Player->GetNetMode() == NM_Client);
    return FReply::Handled();
}

void SGHGalaxyMap::VisitHome(bool bLand)
{
    if (Player.IsValid() && !IsVisiting() && Canvas->IsActiveSelected())
    {
        if (!Hotbar) Hotbar = MakeShared<GH::Pack::FHotbar>();
        ChartPage = ChildSlot.GetWidget();
        ChildSlot[SNew(SGHPlanetView, Player.Get(), Canvas->Selected())
            .AutoLand(bLand).Hotbar(Hotbar).OnReturn(this, &SGHGalaxyMap::ReturnToChart)];
    }
}

void SGHGalaxyMap::ReturnToChart()
{
    ChildSlot[ChartPage.ToSharedRef()];
    ChartPage.Reset();
}

void SGHGalaxyMap::UpdateDetails()
{
    using namespace GH::ChartStyle;
    const auto& P = Canvas->Selected();
    const bool bCenter = P.Previous == INDEX_NONE;
    const auto Accent = GH::StarArt::Tint(P);
    const auto Stack = SNew(SVerticalBox);
    Stack->AddSlot().HAlign(HAlign_Center).AutoHeight().Padding(0, 8)
    [
        SNew(SBox).WidthOverride(186).HeightOverride(186)
        [
            SNew(SImage).Image(Canvas->Portrait())
        ]
    ];
    Stack->AddSlot().AutoHeight()[Caption(P.Id + TEXT("   /   ") +
        (P.bHome ? FString(TEXT("共享星球")) : bCenter ? FString(TEXT("中央主星")) : P.Arm + TEXT("臂 · 资源星球")), 11, Accent, true)];
    Stack->AddSlot().AutoHeight().Padding(0, 5, 0, 2)[Caption(P.Name, 22, FLinearColor::White, true)];
    const auto AddInfo = [&](const TCHAR* Key, const FString& Value)
    {
        Stack->AddSlot().AutoHeight().Padding(0, 15, 0, 4)[Caption(Key, 11, Muted)];
        const auto Content = Caption(Value, 13, Light);
        Content->SetAutoWrapText(true);
        Stack->AddSlot().AutoHeight()[Content];
    };
    AddInfo(TEXT("星球直径"), FString::Printf(TEXT("%d m"), P.DiameterM));
    if (Canvas->IsActiveSelected() && Player.IsValid())
    {
        const auto* State = Player->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (const auto Terrain = State ? State->Home().Terrain() : nullptr)
        {
            TArray<FString> Trails;
            for (const auto& Path : Terrain->Routes())
                Trails.Add(FString::Printf(TEXT("%s %.0f m"),
                    Path.Kind == GH::Planet::EResourceRoute::Wood ? TEXT("河岸林") : TEXT("铜矿洞"), Path.LengthM));
            if (!Trails.IsEmpty()) AddInfo(TEXT("从台地出发采集"), FString::Join(Trails, TEXT("   /   ")));
        }
    }
    if (P.bHome)
    {
        AddInfo(TEXT("地貌"), TEXT("山脊、平原、岩洞"));
        AddInfo(TEXT("通行规则"), TEXT("联调星球 · 共同探索"));
    }
    else
    {
        AddInfo(bCenter ? TEXT("公共设施") : TEXT("可采资源"),
                bCenter ? FString(TEXT("任务大厅、商店、家园登记处")) : P.Resources);
        AddInfo(TEXT("通行规则"), bCenter ? TEXT("公共安全区") : P.bFree ? TEXT("免费往返") : TEXT("普通航线"));
    }
    if (!bCenter) AddInfo(TEXT("从主星出发"), Canvas->Route());
    Details->SetContent(Stack);
}

#undef LOCTEXT_NAMESPACE
