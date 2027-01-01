#include "UI/GHResultText.h"
#include "UI/Galaxy/SGHGalaxyMap.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Home/GHHome.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "UI/Galaxy/SGHGalaxyCanvas.h"
#include "UI/GHUIStyle.h"
#include "UI/SGHMovableWindow.h"
#include "Widgets/SOverlay.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHResourceRoutes.h"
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

void SGHGalaxyMap::Construct(const FArguments& Args, APlayerController* Controller)
{
    Player = Controller;
    OnVisit = Args._OnVisit;
    ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Center)
    [
        SNew(STextBlock).Text(LOCTEXT("Sync", "正在接收公共星图…"))
    ];
}

void SGHGalaxyMap::Tick(const FGeometry&, double, float)
{
    using namespace GH::UIStyle;
    // 本地控制器可能早于 GameState 和首个网络快照就绪。
    if (!Player.IsValid()) return;
    if (Canvas)
    {
        if (!Canvas->HasSelection()) return;
        const auto* Session = Player->FindComponentByClass<UGHPlayerSession>();
        const auto* Inventory = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Viewer != FGHActorIntent::From(Player.Get()) || (Session && JournalRevision != Session->State().Revision) ||
            (Inventory && InventoryRevision != Inventory->GetSnapshot().Revision)) UpdateDetails();
        return;
    }
    auto* State = Player->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return;
    if (State->GetChart().bFailed || !State->Planet().Error().IsEmpty())
    {
        ChildSlot[SNew(STextBlock).Text(State->Planet().Error().IsEmpty() ? LOCTEXT("Error", "星图或地表生成失败，请检查服务端种子和模板配置。") : State->Planet().Error())];
        Player.Reset();
        return;
    }
    // 星图可能比玩法规则先到。等生成描述校验通过后再创建一次完整画布。
    const auto& Home = State->Planet().Node();
    if (!Home) return;
    auto Chart = State->GetChart();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven chart ready: seed=%u planets=%d"), Chart.Seed, Chart.Planets.Num());
    Chart.Planets.Append(Chart.Homes);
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
                        [MakeCaption(FText::FromString(FString::Printf(TEXT("星球详情     /     种子 %u"), Chart.Seed)), 11, Cyan)]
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
                        .Visibility_Lambda([Weak = Canvas.ToWeakPtr(), PC = Player]
                        {
                            const auto Map = Weak.Pin();
                            const auto* Site = Map && Map->HasSelection() ? GetDefault<UGHPlanetCatalog>()->Find(Map->Selected().Id) : nullptr;
                            if (!Site) return EVisibility::Collapsed;
                            const auto* Game = PC.IsValid() ? PC->GetWorld()->GetGameState<AGHGalaxyGameState>() : nullptr;
                            if (!Map->IsActiveSelected() && (!Game || !GH::Home::Allowed(*PC.Get(), EGHHomeRight::Visit) ||
                                !GetDefault<UGHPlanetCatalog>()->CanFly(Game->GetChart().Generation.PlanetId,
                                    Site->Id, Game->GetChart().HasTestHome())))
                                return EVisibility::Collapsed;
                            if (!Map->IsActiveSelected() && Site->Role == EGHPlanetRole::Home)
                            {
                                const auto* Homes = PC.IsValid() ? PC->FindComponentByClass<UGHHomeComponent>() : nullptr;
                                const auto* View = Homes ? Homes->Find(Site->Id) : nullptr;
                                if (!View || !View->bCanVisit)
                                    return EVisibility::Collapsed;
                            }
                            return EVisibility::Visible;
                        })
                        .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                        .Text_Lambda([Weak = Canvas.ToWeakPtr()]
                        {
                            auto Map = Weak.Pin();
                            if (!Map || !Map->HasSelection()) return FText();
                            return Map->IsActiveSelected() ? LOCTEXT("Current", "回到当前星球") : LOCTEXT("Visit", "免费乘航班");
                        })
                        .OnClicked(this, &SGHGalaxyMap::EnterSelected)
                    ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(STextBlock).AutoWrapText(true).Text_Lambda([Weak = Player]
                        {
                            const auto* Travel = Weak.IsValid() ? Weak->FindComponentByClass<UGHPlanetTravel>() : nullptr;
                            return !Travel ? FText() : Travel->Result == EGHResult::Success ? Travel->Status() : GH::UI::ResultText(Travel->Result);
                        })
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
    State->OnChartChanged.AddSP(Canvas.ToSharedRef(), &SGHGalaxyCanvas::RefreshSites);
    // 隔离和恢复不会改变产权版本，出发地与目的地都以最新权限快照为准。
    if (auto* Homes = Player->FindComponentByClass<UGHHomeComponent>())
        Homes->OnHomesChanged.AddSP(this, &SGHGalaxyMap::UpdateDetails);
    Canvas->SelectHome();
    VisitHome();
}

void SGHGalaxyMap::SelectResidence()
{
    const auto* Homes = Player.IsValid() ? Player->FindComponentByClass<UGHHomeComponent>() : nullptr;
    if (!Canvas || !Homes || Homes->Homes.IsEmpty()) return;
    const auto* Site = Homes->Homes.FindByPredicate([](const auto& Row){ return Row.bOwner; });
    if (!Site) Site = Homes->Homes.FindByPredicate([](const auto& Row){ return Row.bFree; });
    Canvas->SelectPlanet(Site ? Site->Id : Homes->Homes[0].Id);
}

FReply SGHGalaxyMap::EnterSelected()
{
    if (!Player.IsValid() || !Canvas->HasSelection()) return FReply::Handled();
    if (Canvas->IsActiveSelected()) VisitHome();
    else if (Viewer.Resolve(Player.Get()))
    {
        if (auto* Travel = Player->FindComponentByClass<UGHPlanetTravel>()) Travel->Visit(Canvas->Selected().Id);
    }
    return FReply::Handled();
}

void SGHGalaxyMap::VisitHome()
{
    if (Player.IsValid() && Canvas->IsActiveSelected())
        OnVisit.ExecuteIfBound(Canvas->Selected());
}

void SGHGalaxyMap::UpdateDetails()
{
    using namespace GH::UIStyle;
    if (!Player.IsValid() || !Canvas->HasSelection()) return;
    Viewer = FGHActorIntent::From(Player.Get());
    const auto& P = Canvas->Selected();
    const bool bCenter = P.Previous == INDEX_NONE;
    const auto* State = Player->GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Site = Catalog->Find(P.Id);
    const auto Stack = SNew(SVerticalBox);
    const auto Port = PortOptions(P.Id);
    if (Site && Site->Role == EGHPlanetRole::Home)
    {
        Stack->AddSlot().AutoHeight()[HomeOptions(P.Id)];
        Stack->AddSlot().AutoHeight()[Port];
        Details->SetContent(Stack);
        return;
    }
    const auto Accent = GH::StarArt::Tint(P);
    Stack->AddSlot().HAlign(HAlign_Center).AutoHeight().Padding(0, 8)
    [
        SNew(SBox).WidthOverride(186).HeightOverride(186)
        [
            SNew(SImage).Image(Canvas->Portrait())
        ]
    ];
    Stack->AddSlot().AutoHeight()[MakeCaption(FText::FromString(P.Id + TEXT("   /   ") +
        (P.bFrontier ? FString(TEXT("边境星 · 轨道争夺")) : P.bHome ? FString(TEXT("测试家园")) :
            bCenter ? FString(TEXT("中央主星")) : P.Arm + TEXT("臂 · 资源星球"))), 11, Accent)];
    Stack->AddSlot().AutoHeight().Padding(0, 5, 0, 2)[MakeCaption(FText::FromString(P.Name), 22, FLinearColor::White)];
    const auto AddInfo = [&](const TCHAR* Key, const FString& Value)
    {
        Stack->AddSlot().AutoHeight().Padding(0, 15, 0, 4)[MakeCaption(FText::FromString(Key), 11, Muted, false)];
        Stack->AddSlot().AutoHeight()[Paragraph(Value, Light, 13)];
    };
    AddInfo(TEXT("星球直径"), FString::Printf(TEXT("%d m"), P.DiameterM));
    if (P.bFrontier)
    {
        using Phase = EGHFrontierPhase;
        FString Status;
        switch (P.FrontierPhase)
        {
        case Phase::Open: Status = TEXT("中立 · 可报名"); break;
        case Phase::Matching: Status = TEXT("邀战中 · 等待应战"); break;
        case Phase::Duel: Status = TEXT("交战中 · 暂停报名"); break;
        case Phase::Occupied: Status = TEXT("当前控制人 · ") + P.Occupier; break;
        case Phase::Recovery: Status = TEXT("中立 · 战区复原中"); break;
        case Phase::Offline: Status = TEXT("战区尚未就绪"); break;
        }
        AddInfo(TEXT("轨道控制权"), Status);
        AddInfo(TEXT("参战入口"), TEXT("仅开放轨道战。带上飞船，在 C 主星服务站按 J，选择「银河协作」中的「F1 边境争夺」。"));
        AddInfo(TEXT("结算范围"), TEXT("双方自愿报名，胜负只影响本星控制权和参战押金。"));
        AddInfo(TEXT("星图位置"), Canvas->Route());
        Details->SetContent(Stack);
        return;
    }
    if (Canvas->IsActiveSelected() && State)
    {
        if (const auto Terrain = State->Planet().Terrain())
        {
            TArray<FString> Trails;
            for (const auto& Path : Terrain->Routes())
                Trails.Add(FString::Printf(TEXT("%s %.0f m"),
                    Path.Kind == GH::Planet::EResourceRoute::Wood ? TEXT("河岸林") : TEXT("铜矿洞"), Path.LengthM));
            if (!Trails.IsEmpty()) AddInfo(TEXT("从台地出发采集"), FString::Join(Trails, TEXT("   /   ")));
        }
    }
    if (!P.Resources.IsEmpty()) AddInfo(bCenter ? TEXT("公共设施") : TEXT("物产与营地"), P.Resources);
    if (bCenter && State && !State->GetChart().HasTestHome())
    {
        const auto AddDestination = [&](const FGHChartPlanet& Node, const FString& Label)
        {
            Stack->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
            [
                ActionButton(FName(*(TEXT("Select") + Node.Id)), FText::FromString(Label),
                    [Weak = Canvas.ToWeakPtr(), Id = Node.Id]
                    {
                        const auto Map = Weak.Pin();
                        return Map ? Map->SelectPlanet(Id) : FReply::Handled();
                    })
            ];
        };
        if (const auto* Border = State->GetChart().Planets.FindByPredicate([](const auto& Node){ return Node.bFrontier; }))
            AddDestination(*Border, Border->Id + TEXT("    ·    边境争夺"));
        for (const auto& Home : State->GetChart().Homes)
            AddDestination(Home, Home.Name + TEXT("    ·    租购与访问"));
    }
    if (!Site) AddInfo(TEXT("通行规则"), TEXT("尚未开放"));
    else if (Canvas->IsActiveSelected()) AddInfo(TEXT("公共航班"), TEXT("在星港登船区选择目的地，往返免费。"));
    else if (State && Catalog->CanFly(State->GetChart().Generation.PlanetId, P.Id, State->GetChart().HasTestHome()))
        AddInfo(TEXT("公共航班"), bCenter ? TEXT("免费直达中央主星") : TEXT("免费直达 · 可从当地星港返回"));
    else AddInfo(TEXT("公共航班"), TEXT("请先返回中央主星中转。"));
    Stack->AddSlot().AutoHeight()[Port];
    if (!bCenter) AddInfo(TEXT("星图位置"), Canvas->Route());
    Details->SetContent(Stack);
}

#undef LOCTEXT_NAMESPACE
