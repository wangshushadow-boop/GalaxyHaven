#include "Galaxy/SGHGalaxyCanvas.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "Components/DynamicMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHFallenRock.h"
#include "Planet/SGHPlanetView.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStarViewTest, "GalaxyHaven.Chart.Projection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHStarViewTest::RunTest(const FString&)
{
    FGHGalaxyChart Chart;
    Chart.Planets.AddDefaulted(2);
    Chart.Planets[1].Position = FVector2f(.25f, .5f);
    const FVector2f Size(800, 600);
    FGHStarView View;
    const auto Anchor = View.Project(Chart.Planets[1].Position, Size);
    TestTrue(TEXT("中心和纵轴方向"), Anchor.Equals(FVector2f(469, 162), .01f));
    View.ZoomAt(2, Anchor, Size);
    TestTrue(TEXT("缩放保持指针下的星球位置"), View.Project(Chart.Planets[1].Position, Size).Equals(Anchor, .01f));
    const FVector2f Shift(83, -32);
    View.Pan(Shift, Size);
    TestEqual(TEXT("平移后仍能点选"), View.Hit(Chart, Anchor + Shift, Size), 1);
    TestEqual(TEXT("原位置变为空白"), View.Hit(Chart, Anchor, Size), INDEX_NONE);
    View.ZoomAt(100, Anchor, Size);
    TestEqual(TEXT("最大倍率"), View.Zoom, 6.f);
    View.ZoomAt(-100, Anchor, Size);
    TestEqual(TEXT("最小倍率"), View.Zoom, .65f);
    View.Pan(FVector2f(1e5f), Size);
    TestTrue(TEXT("平移受限"), View.Offset.Equals(FVector2f(1.f)));
    return true;
}

namespace
{
    TSharedPtr<SWidget> FindWidget(const TSharedRef<SWidget>& Widget, FName Name)
    {
        if (Widget->GetType() == Name || Widget->GetTag() == Name)
        {
            return Widget;
        }
        auto* Children = Widget->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
        {
            if (auto Found = FindWidget(Children->GetChildAt(I), Name)) return Found;
        }
        return nullptr;
    }

    TSharedPtr<SGHGalaxyCanvas> FindChart(const TSharedRef<SWidget>& Widget)
    {
        return StaticCastSharedPtr<SGHGalaxyCanvas>(FindWidget(Widget, TEXT("SGHGalaxyCanvas")));
    }

    TSharedPtr<SGHPlanetView> PlanetView()
    {
        return StaticCastSharedPtr<SGHPlanetView>(FindWidget(
            FSlateApplication::Get().GetGameViewport().ToSharedRef(), TEXT("SGHPlanetView")));
    }

    bool ClickButton(FName Tag)
    {
        auto& Slate = FSlateApplication::Get();
        if (const auto View = PlanetView(); View && View->IsMouseLook())
        {
            const FKeyEvent Escape(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0);
            Slate.ProcessKeyDownEvent(Escape);
            Slate.ProcessKeyUpEvent(Escape);
        }
        auto Button = FindWidget(Slate.GetGameViewport().ToSharedRef(), Tag);
        if (!Button || !Button->GetVisibility().IsVisible()) return false;
        auto Window = Slate.FindWidgetWindow(Button.ToSharedRef());
        if (!Window) return false;
        const auto& Geo = Button->GetCachedGeometry();
        const auto P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        auto Path = Slate.LocateWindowUnderMouse(P, {Window.ToSharedRef()});
        if (!Path.ContainsWidget(Button.Get())) return false;
        const auto Left = EKeys::LeftMouseButton;
        const auto Event = [&](TSet<FKey> Keys)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, P, P, Keys, Left, 0, FModifierKeysState());
        };
        Slate.RoutePointerMoveEvent(Path, Event({}), false);
        if (!Button->IsHovered()) return false;
        Slate.RoutePointerDownEvent(Path, Event({Left}));
        Slate.RoutePointerUpEvent(Path, Event({}));
        return true;
    }

    void CaptureHome(const TCHAR* Name)
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("HomeScreenshots")))
        {
            FScreenshotRequest::RequestScreenshot(FString(Name), true, false);
        }
    }

    void SendWalkKey(FKey Key, bool bPressed)
    {
        const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
        if (bPressed) FSlateApplication::Get().ProcessKeyDownEvent(Event);
        else FSlateApplication::Get().ProcessKeyUpEvent(Event);
    }

    bool PointAtHome(FVector2D P, bool bClick)
    {
        auto& Slate = FSlateApplication::Get();
        const auto View = Slate.GetGameViewport().ToSharedRef();
        const auto Scene = FindWidget(View, TEXT("SGHPlanetView"));
        const auto Window = Slate.FindWidgetWindow(View);
        const auto& Geo = View->GetCachedGeometry();
        const auto Left = EKeys::LeftMouseButton;
        const auto Screen = Geo.LocalToAbsolute(P * FVector2D(Geo.GetLocalSize()));
        auto Path = Slate.LocateWindowUnderMouse(Screen, {Window.ToSharedRef()});
        if (!Path.ContainsWidget(Scene.Get())) return false;
        const auto Mouse = [&](TSet<FKey> Keys)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Screen, Screen, Keys,
                Left, 0, FModifierKeysState());
        };
        Slate.RoutePointerMoveEvent(Path, Mouse({}), false);
        if (bClick)
        {
            Slate.RoutePointerDownEvent(Path, Mouse({Left}));
            Slate.RoutePointerUpEvent(Path, Mouse({}));
        }
        return true;
    }

    // 在角色可见的地面上派发真实的点击事件，并沿原射线比较施工前后的碰撞。
    bool ClickBrush(APlayerController& PC, GH::Planet::ETool Tool, FName Button, double Side,
        FHitResult* TunnelEntrance = nullptr)
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC.GetPawn());
        if (!Walker || !ClickButton(Button)) return false;
        FVector2D Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        // 坡面与镜头的夹角随种子而变，从指定方向寻找可见、可施工的像素。
        for (double Offset : {0., -.08, .08, -.16, .16})
        for (int32 Row = 0; Row < 25; ++Row)
        {
            const FVector2D P(.5 + Side + Offset, .44 - .024 * ((Row + 1) / 2) * (Row % 2 ? 1 : -1));
            FVector Eye, Aim;
            if (!PC.DeprojectScreenPositionToWorld(P.X * Pixels.X, P.Y * Pixels.Y, Eye, Aim)) continue;
            FHitResult Before;
            if (Walker->TraceBrush(Tool, Eye, Aim, Before) != GH::Planet::EBrushResult::Ready ||
                FVector::Dist(Before.ImpactPoint, Walker->GetActorLocation()) < 330) continue;
            if (!PointAtHome(P, true)) continue;
            FHitResult After;
            const bool bHit = PC.GetWorld()->LineTraceSingleByChannel(After, Eye, Eye + Aim * 4000,
                ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeEditTest), true, Walker));
            const double Delta = bHit ? After.Distance - Before.Distance : 4000;
            UE_LOG(LogTemp, Display, TEXT("Brush test %s collision change=%.1fcm"), *Button.ToString(), Delta);
            if (Tool == GH::Planet::ETool::Fill) return Delta < -100;
            if (Tool == GH::Planet::ETool::Dig) return Delta > 140;
            if (TunnelEntrance) *TunnelEntrance = Before;
            // 用实际角色胶囊检查整段，排除只打通一条细缝的情况。
            return Delta > 570 && !PC.GetWorld()->SweepTestByChannel(Before.ImpactPoint,
                Before.ImpactPoint + Aim * 500, Walker->GetActorQuat(), ECC_Pawn,
                Walker->GetCapsuleComponent()->GetCollisionShape(),
                FCollisionQueryParams(SCENE_QUERY_STAT(HomePassageTest), false, Walker));
        }
        return false;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArrivalTest, "GalaxyHaven.Chart.Arrival",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHArrivalTest::RunTest(const FString&)
{
    auto* World = GEngine->GameViewport->GetWorld();
    if (World->GetNetMode() != NM_Standalone) return true;
    auto* PC = World->GetFirstPlayerController();
    const auto Start = MakeShared<FVector>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Time = FPlatformTime::Seconds()]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if ((!Walker || !Walker->GetCharacterMovement()->IsMovingOnGround()) && FPlatformTime::Seconds()-Time < 15)
            return false;
        if (!TestNotNull(TEXT("单机启动后直接控制地表角色"), Walker)) return true;
        const auto* Mesh = Walker->GetMesh();
        TestTrue(TEXT("使用 Quinn 和第三人称动画蓝图"), Mesh->GetSkeletalMeshAsset() &&
            Mesh->GetSkeletalMeshAsset()->GetName() == TEXT("SKM_Quinn_Simple") &&
            Mesh->GetAnimInstance() && Mesh->GetAnimInstance()->GetClass()->GetName() == TEXT("ABP_Unarmed_C"));
        const auto View = PlanetView();
        TestTrue(TEXT("无需点击即可输入"), View && View->HasKeyboardFocus());
        TestTrue(TEXT("环视捕获鼠标"), View && View->HasMouseCapture());
        if (!View) return true;
        const auto& Geo = View->GetCachedGeometry();
        FVector2D Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        UE_LOG(LogTemp, Display, TEXT("Arrival viewport: %.0fx%.0f HUD scale %.3f"), Pixels.X, Pixels.Y,
            Pixels.X/Geo.GetLocalSize().X);
        TestTrue(TEXT("工具栏保留布局空间"), Geo.GetLocalSize().X >= 950 && Geo.GetLocalSize().Y >= 630);
        CaptureHome(TEXT("Arrival"));
        return true;
    }));
    // 高分辨率截图会阻塞渲染帧，等截图完成再开始计时。
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([PC, Start]
    {
        if (FScreenshotRequest::IsScreenshotRequested()) return false;
        if (PC->GetPawn()) *Start = PC->GetPawn()->GetActorLocation();
        SendWalkKey(EKeys::LeftShift,true);
        SendWalkKey(EKeys::W,true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.45f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Start]
    {
        SendWalkKey(EKeys::W,false);
        SendWalkKey(EKeys::LeftShift,false);
        const double Travel = PC->GetPawn() ? FVector::Dist(*Start,PC->GetPawn()->GetActorLocation()) : 0;
        UE_LOG(LogTemp,Display,TEXT("Arrival walk: %.1f cm"), Travel);
        TestTrue(TEXT("首次按 Shift + W 移动"), Travel > 25);
        auto View = PlanetView();
        if (!TestTrue(TEXT("默认鼠标环视"), View && View->IsMouseLook())) return true;
        const auto& Geo = View->GetCachedGeometry();
        const auto P = View->AimPoint();
        const FVector2D Delta(180,420);
        const FPointerEvent Motion(0,P+Delta,P,TSet<FKey>{},EKeys::Invalid,0,FModifierKeysState());
        View->OnMouseMove(Geo,Motion);
        TestTrue(TEXT("无按键环视可跨过头顶"), View->Elevation < -90);
        SendWalkKey(EKeys::Home,true);
        SendWalkKey(EKeys::Home,false);
        const FPointerEvent Zoom(0,P,P,TSet<FKey>{},EKeys::MouseScrollUp,6,FModifierKeysState());
        View->OnMouseWheel(Geo,Zoom);
        TestTrue(TEXT("拉近突破旧下限并保留阻尼"), View->CameraDistance < 200 && View->CurrentDistance > 300);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.75f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (auto View = PlanetView()) TestTrue(TEXT("滚轮缩放收敛"), View->CurrentDistance < 150);
        SendWalkKey(EKeys::V,true);
        SendWalkKey(EKeys::V,false);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,PC]
    {
        auto View = PlanetView();
        TestTrue(TEXT("整星视角保持控制原地表角色"), View && View->CurrentDistance > 40000 &&
            Cast<AGHPlanetCharacter>(PC->GetPawn()));
        CaptureHome(TEXT("OrbitZoom"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]
    {
        SendWalkKey(EKeys::Home,true);
        SendWalkKey(EKeys::Home,false);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        SendWalkKey(EKeys::Escape,true);
        SendWalkKey(EKeys::Escape,false);
        auto View = PlanetView();
        TestTrue(TEXT("Home 回到地表，Esc 释放鼠标"), View && FMath::Abs(View->CurrentDistance - 400) < 2 &&
            !View->IsMouseLook() && !View->HasMouseCapture());
        if (!View) return true;
        auto& Slate = FSlateApplication::Get();
        const auto& Geo = View->GetCachedGeometry();
        const FVector2D P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        const auto Path = Slate.LocateWindowUnderMouse(P, {Slate.FindWidgetWindow(View.ToSharedRef()).ToSharedRef()});
        const auto Mouse = [&](FKey Key, TSet<FKey> Keys, FVector2D Delta = FVector2D::ZeroVector)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, P + Delta, P, Keys, Key, 0, FModifierKeysState());
        };
        const auto Escape = []
        {
            SendWalkKey(EKeys::Escape,true);
            SendWalkKey(EKeys::Escape,false);
        };
        const auto CheckLook = [&](const TCHAR* Step)
        {
            const auto Before = View->Camera->GetActorQuat();
            Slate.RoutePointerMoveEvent(Path, Mouse(EKeys::Invalid, {}, FVector2D(45,0)), false);
            View->FollowCharacter();
            TestTrue(Step, View->IsMouseLook() && View->HasKeyboardFocus() && View->HasMouseCapture() &&
                View->GetCursor() == EMouseCursor::None && !View->Camera->GetActorQuat().Equals(Before));
        };
        Escape();
        CheckLook(TEXT("再次按 Esc 恢复无按键环视"));
        Escape();
        const auto Right = EKeys::RightMouseButton;
        Slate.RoutePointerDownEvent(Path, Mouse(Right, {Right}));
        Slate.RoutePointerUpEvent(Path, Mouse(Right, {}));
        CheckLook(TEXT("松开右键后仍能环视"));
        if (View->IsMouseLook()) Escape();
        const auto Left = EKeys::LeftMouseButton;
        Slate.RoutePointerDownEvent(Path, Mouse(Left, {Left}));
        Escape();
        Slate.RoutePointerUpEvent(Path, Mouse(Left, {}));
        CheckLook(TEXT("按住左键期间用 Esc 恢复环视"));
        Slate.SetKeyboardFocus(Slate.GetGameViewport());
        TestTrue(TEXT("焦点离开地表时释放鼠标"), !View->HasMouseCapture() && !View->IsMouseLook());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.2f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("ResumeLook")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.2f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        auto View = PlanetView();
        if (!View) return true;
        const auto Before = View->Camera->GetActorQuat();
        const double Distance = View->CameraDistance;
        TestTrue(TEXT("点击恢复环视取回焦点和鼠标"), ClickButton(TEXT("ResumeLook")) &&
            View->HasKeyboardFocus() && View->IsMouseLook());
        View->FollowCharacter();
        TestTrue(TEXT("恢复环视保留朝向和缩放"), View->Camera->GetActorQuat().Equals(Before) &&
            View->CameraDistance == Distance);
        TestTrue(TEXT("从地表返回星图"), ClickButton(TEXT("LeaveHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("ArrivalChart")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("可从星图打开背包"), ClickButton(TEXT("ToggleBag")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("ArrivalBag")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("从背包返回星图"), ClickButton(TEXT("ToggleBag")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHChartMouseTest, "GalaxyHaven.Chart.Mouse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHChartMouseTest::RunTest(const FString&)
{
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        auto& Slate = FSlateApplication::Get();
        auto Viewport = Slate.GetGameViewport();
        auto Canvas = Viewport ? FindChart(Viewport.ToSharedRef()) : nullptr;
        if (!Canvas)
        {
            AddError(TEXT("未找到当前游戏视口中的星图"));
            return true;
        }
        const auto* State = GEngine->GameViewport->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->GetChart().Planets.Num() != 25)
        {
            AddError(TEXT("公共星图尚未就绪"));
            return true;
        }
        Canvas->ResetView();
        const auto Geometry = Canvas->GetCachedGeometry();
        const FVector2f Size(Geometry.GetLocalSize());
        const auto& First = State->GetChart().Planets[1];
        const auto Star = FGHStarView().Project(First.Position, Size);
        const auto Center = Size * .5f;
        const auto Left = EKeys::LeftMouseButton;
        const auto Window = Slate.FindWidgetWindow(Canvas.ToSharedRef());
        if (!TestTrue(TEXT("星图窗口就绪"), Window.IsValid())) return true;
        const auto PathAt = [&](FVector2f Point)
        {
            return Slate.LocateWindowUnderMouse(Geometry.LocalToAbsolute(Point), {Window.ToSharedRef()});
        };
        if (!PathAt(Star).ContainsWidget(Canvas.Get()))
        {
            AddError(TEXT("首站未命中星图画布"));
            return true;
        }
        const TSet<FKey> Held{Left}, Empty;
        const auto Mouse = [&](FVector2f Point, const TSet<FKey>& Buttons, FKey Key, float Scroll = 0.f)
        {
            const auto Screen = Geometry.LocalToAbsolute(Point);
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Screen, Screen, Buttons,
                                 Key, Scroll, FModifierKeysState());
        };
        const auto Click = [&](FVector2f P)
        {
            Slate.RoutePointerDownEvent(PathAt(P), Mouse(P, Held, Left));
            Slate.RoutePointerUpEvent(PathAt(P), Mouse(P, Empty, Left));
        };

        // 在游戏自己的 Slate 路径分派事件，不移动系统鼠标。
        Click(Center);
        Slate.RouteMouseWheelOrGestureEvent(PathAt(Star), Mouse(Star, Empty, EKeys::MouseScrollUp, 1));
        TestEqual(TEXT("滚轮放大"), Canvas->ZoomPercent(), 120);
        Click(Star);
        TestEqual(TEXT("点击选中初林"), Canvas->Selected().Id, First.Id);
        TestTrue(TEXT("详情列出主星和所选星球"), Canvas->Route().Contains(First.Name) && Canvas->Route().Contains(TEXT("银河中心")));
        Canvas->ResetView();
        Slate.RoutePointerDownEvent(PathAt(Star), Mouse(Star, Held, Left));
        Slate.RoutePointerMoveEvent(PathAt(Center), Mouse(Center, Held, EKeys::Invalid), false);
        Slate.RoutePointerUpEvent(PathAt(Center), Mouse(Center, Empty, Left));
        TestEqual(TEXT("拖动松开不会切换星球"), Canvas->Selected().Id, First.Id);
        Click(Center * 2.f - Star);
        TestEqual(TEXT("点击平移后的主星"), Canvas->Selected().Id, FString(TEXT("C")));
        Canvas->ResetView();
        if (State->GetLocalHome())
        {
            Click(FGHStarView().Project(State->GetLocalHome()->Position, Size));
            TestEqual(TEXT("点击私人家园"), Canvas->Selected().Id, FString(TEXT("H1")));
        }
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildTest, "GalaxyHaven.Chart.Building",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBuildTest::RunTest(const FString&)
{
    using namespace GH::Building;
    auto* World = GEngine->GameViewport->GetWorld();
    if (World->GetNetMode() != NM_Standalone) return true;
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    auto* PC = World->GetFirstPlayerController();
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    auto Chart = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
    if (!State || !PC || !Chart || !State->GetLocalHome()) return false;
    Chart->SelectHome();
    const auto Saved = State->HomeTerrain;
    const auto Parts = MoveTemp(State->HomePieces);
    const auto& Home = *State->GetLocalHome();
    State->HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(*Home.HomeSeed, Home.DiameterM);
    const auto Original = PC->GetViewTarget();
    const auto WaitForHouse = [PC, Original, Start = FPlatformTime::Seconds()]
    {
        return PC->GetViewTarget() != Original || FPlatformTime::Seconds() - Start > 30;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("进入测试家园"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(WaitForHouse));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("降落"), ClickButton(TEXT("Land")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.7f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("打开建造栏"), ClickButton(TEXT("BuildMode")));
        return true;
    }));
    const auto Point = MakeShared<FVector2D>(FVector2D::ZeroVector);
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State, Point, Angle = 0, Next = 0.]() mutable
    {
        if (FPlatformTime::Seconds() < Next) return false;
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || !ClickButton(TEXT("Foundation")))
        {
            AddError(TEXT("未能选择地基"));
            return true;
        }
        FVector2D Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        FPiece Plan;
        const FVector Body = Walker->GetActorLocation();
        TestTrue(TEXT("禁止覆盖角色"), Walker->Build(Body, -Walker->GetActorUpVector(), EPart::Foundation,
            0, Plan, true) != EPlacement::Ready && State->GetHomePieces().IsEmpty());
        for (double X : {.67,.33,.58,.42,.76,.24,.5,.83,.17})
        for (int32 Row = 0; Row < 26; ++Row)
        {
            const FVector2D P(X, .44 + .015 * ((Row+1)/2) * (Row%2 ? 1 : -1));
            FVector Eye, Aim;
            if (!PC->DeprojectScreenPositionToWorld(P.X*Pixels.X, P.Y*Pixels.Y, Eye, Aim)) continue;
            const auto Preview = Walker->Build(Eye, Aim, EPart::Foundation, 1, Plan, false);
            // 四角与屋顶也要在角色 12 米的施工范围内。
            if (Preview != EPlacement::Ready || !FMath::IsWithinInclusive(FVector::Dist(Body, Plan.Floor.GetLocation()), 420., 830.) ||
                (Plan.Floor.GetLocation()-Body).Dot(Walker->GetActorUpVector()) > 10) continue;
            TestTrue(TEXT("没有地基不能悬空放墙"), Walker->Build(Eye, Aim, EPart::Wall, 0, Plan, true) == EPlacement::NeedFloor);
            *Point = P;
            SendWalkKey(EKeys::R, true);
            SendWalkKey(EKeys::R, false);
            PointAtHome(P, false);
            return true;
        }
        // 着陆后可能正对山坡，转向其他方向寻找平地。
        if (++Angle < 8)
        {
            const auto View = PlanetView();
            View->Heading = View->Heading.RotateAngleAxis(45, Walker->GetActorUpVector());
            View->Elevation = -28;
            Next = FPlatformTime::Seconds() + .15;
            return false;
        }
        AddError(TEXT("未找到可建造的地面"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]
    {
        TestTrue(TEXT("预览不修改建造数据"), State->GetHomePieces().IsEmpty());
        CaptureHome(TEXT("BuildPreview"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State, Point]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || Point->IsZero()) return true;
        const auto& Placed = State->GetHomePieces();
        PointAtHome(*Point, true);
        if (!TestEqual(TEXT("单击放置地基"), Placed.Num(), 1)) return true;
        const auto Floor = Placed[0].Floor;
        const auto Up = Floor.GetUnitAxis(EAxis::Z);
        const auto Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface"));
        TestTrue(TEXT("地基朝向与当地径向一致"), Surface && Up.Dot((Floor.GetLocation() -
            Surface->GetComponentLocation()).GetSafeNormal()) > .99999);
        FVector2D Pixels, Screen;
        GEngine->GameViewport->GetViewportSize(Pixels);
        if (!PC->ProjectWorldLocationToScreen(Floor.TransformPosition(FVector(40,20,0)), Screen)) return true;
        *Point = Screen / Pixels;
        FVector Eye, Aim;
        PC->DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Eye, Aim);
        FPiece Plan;
        const auto Adjacent = Walker->Build(Eye,Aim,EPart::Foundation,0,Plan,false);
        TestTrue(TEXT("邻接地基预览保持同一平面，间距四米"), Adjacent != EPlacement::Miss &&
            FMath::IsNearlyEqual(FVector::Dist(Plan.Floor.GetLocation(), Floor.GetLocation()),400.,.1) &&
            FMath::Abs(Up.Dot(Plan.Floor.GetLocation() - Floor.GetLocation())) < .1);
        TestTrue(TEXT("屋顶需要支撑"), Walker->Build(Eye,Aim,EPart::Roof,0,Plan,true) == EPlacement::NeedSupport);
        TestEqual(TEXT("拒绝后状态不变"), Placed.Num(), 1);
        const auto Place = [&](FName Name, EPart Kind, int32 Slot)
        {
            if (!ClickButton(Name)) return false;
            for (int32 I = 0; I < 4; ++I)
            {
                const auto Result = Walker->Build(Eye,Aim,Kind,I,Plan,false);
                if (Result == EPlacement::Ready && Plan.Slot == Slot)
                {
                    const int32 Before = Placed.Num();
                    PointAtHome(*Point, true);
                    return Placed.Num() == Before + 1 && Placed.Last().Kind == Kind &&
                        Placed.Last().Slot == Slot && Placed.Last().Floor.Equals(Floor,.01);
                }
                SendWalkKey(EKeys::R, true);
                SendWalkKey(EKeys::R, false);
            }
            return false;
        };
        for (int32 Slot = 0; Slot < 4; ++Slot)
            TestTrue(TEXT("放置四角立柱"), Place(TEXT("Post"),EPart::Post,Slot));
        TestTrue(TEXT("重复放置被拒绝"), Walker->Build(Eye,Aim,EPart::Post,0,Plan,true) == EPlacement::Occupied);
        const FVector Local = Floor.InverseTransformPosition(Walker->GetActorLocation());
        const int32 Back = FMath::Abs(Local.X) > FMath::Abs(Local.Y) ? (Local.X<0 ? 0 : 2) : (Local.Y<0 ? 1 : 3);
        TestTrue(TEXT("放置后墙"), Place(TEXT("Wall"),EPart::Wall,Back));
        for (int32 Slot = 0; Slot < 4; ++Slot)
            TestTrue(TEXT("放置四边横梁"), Place(TEXT("Beam"),EPart::Beam,Slot));
        TestTrue(TEXT("放置屋顶"), Place(TEXT("Roof"),EPart::Roof,0));
        TestEqual(TEXT("完整模块数量"), Placed.Num(), 11);
        UE_LOG(LogTemp, Display, TEXT("Build test: placed=%d"), Placed.Num());
        if (auto View = PlanetView())
        {
            const auto BodyUp = Walker->GetActorUpVector();
            View->Heading = FVector::VectorPlaneProject(Floor.GetLocation() - Walker->GetActorLocation(),
                BodyUp).GetSafeNormal().RotateAngleAxis(-10,BodyUp);
            View->Elevation = -8;
            View->CameraDistance = 740;
            PointAtHome(FVector2D(.06,.3), false);
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("BuildHouse")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        SendWalkKey(EKeys::B,true);
        SendWalkKey(EKeys::B,false);
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || State->GetHomePieces().Num() != 11) return true;
        const auto Floor = State->GetHomePieces()[0].Floor;
        Walker->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Walker->SetActorLocationAndRotation(Floor.TransformPosition(FVector(0,0,125)), Floor.GetRotation(),
            false, nullptr, ETeleportType::TeleportPhysics);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.65f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || State->GetHomePieces().Num() != 11) return true;
        const auto* Move = Walker->GetCharacterMovement();
        TestTrue(TEXT("角色可以站稳在地基上"), Move->IsMovingOnGround() &&
            Cast<UGHBuildingBox>(Move->CurrentFloor.HitResult.GetComponent()) != nullptr);
        if (!ClickButton(TEXT("Land"))) return true;
        const auto& Wall = State->GetHomePieces()[5];
        const auto Up = Wall.Floor.GetUnitAxis(EAxis::Z);
        const auto Target = Wall.Floor.GetLocation() + Up * 130;
        const auto Eye = Target + Wall.Pose().TransformVector(FVector(-850,470,350));
        PC->GetViewTarget()->SetActorLocationAndRotation(Eye, FRotationMatrix::MakeFromXZ(Target - Eye, Up).Rotator());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("BuildOverview")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("建造后离开家园"), ClickButton(TEXT("LeaveHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("重进建筑场景"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(WaitForHouse));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State]
    {
        TInlineComponentArray<UGHBuildingBox*> Boxes(PC->GetViewTarget());
        TestEqual(TEXT("重建全部碰撞"), Boxes.Num(), 11);
        if (State->GetHomePieces().Num() == 11)
        {
            const auto& Floor = State->GetHomePieces()[0].Floor;
            FHitResult Hit;
            TestTrue(TEXT("屋顶可挡住角色"), PC->GetWorld()->LineTraceSingleByChannel(Hit,
                Floor.TransformPosition(FVector(0,0,450)),Floor.GetLocation(),ECC_Pawn) &&
                Cast<UGHBuildingBox>(Hit.GetComponent()) && CastChecked<UGHBuildingBox>(Hit.GetComponent())->PieceIndex == 10);
        }
        TestTrue(TEXT("重进后降落"), ClickButton(TEXT("Land")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    // 先拆一根立柱，剩余支撑仍能承重。再移除其余支撑，验证真实碰撞和球形重力。
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        auto View = PlanetView();
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        const auto& House = State->GetHomePieces();
        if (!View || !Walker || House.Num() != 11) return true;
        const auto& Floor = House[0].Floor;
        Walker->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Walker->SetActorLocationAndRotation(Floor.TransformPosition(FVector(0,0,105)), Floor.GetRotation(),
            false, nullptr, ETeleportType::TeleportPhysics);
        const auto Post = House[1+(House[5].Slot+2)%4].Pose();
        View->Heading = FVector::VectorPlaneProject(Post.GetLocation()-Floor.GetLocation(),
            Floor.GetUnitAxis(EAxis::Z)).GetSafeNormal();
        View->Elevation = 0;
        View->CameraDistance = 230;
        TestTrue(TEXT("进入拆除工具栏"), ClickButton(TEXT("BuildMode")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.55f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11) return true;
        TestTrue(TEXT("选中拆除工具"), ClickButton(TEXT("Dismantle")));
        FVector2D Screen, Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        const auto& Post = House[1+(House[5].Slot+2)%4];
        if (PC->ProjectWorldLocationToScreen(Post.Pose().GetLocation(), Screen))
            PointAtHome(Screen / Pixels, false);
        TestTrue(TEXT("瞄准不拆除"), Post.Fixed());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.16f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("BuildRemove")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11) return true;
        const auto& Post = House[1+(House[5].Slot+2)%4];
        FVector2D Screen, Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        if (PC->ProjectWorldLocationToScreen(Post.Pose().GetLocation(), Screen))
            PointAtHome(Screen / Pixels, true);
        TestTrue(TEXT("鼠标拆掉指定立柱及碰撞"), Post.bRemoved && !Post.Body.IsValid());
        TestTrue(TEXT("剩余支撑仍能承重"), House[10].Fixed() && House[10].Body.IsValid() &&
            !House[10].Body->IsSimulatingPhysics());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        auto View = PlanetView();
        if (!View || !Walker || House.Num() != 11) return true;
        auto* Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface"));
        if (!TestNotNull(TEXT("拆除场景包含星球表面"), Surface)) return true;
        const auto& Wall = House[5];
        const auto Up = Wall.Floor.GetUnitAxis(EAxis::Z);
        const FVector Eye = Walker->GetActorLocation() + Up * 50;
        FPiece Selected;
        TestTrue(TEXT("远端虚假视点无效"), Walker->Dismantle(Eye + Up * 3000,-Up,Selected,true) == EPlacement::Miss);
        for (int32 I = 5; I >= 1; --I)
        {
            if (House[I].bRemoved) continue;
            const auto Aim = (House[I].Pose().GetLocation() - Eye).GetSafeNormal();
            TestTrue(TEXT("拆除剩余墙柱"), Walker->Dismantle(Eye,Aim,Selected,true) == EPlacement::Ready && House[I].bRemoved);
            View->Buildings.Sync(*PC->GetViewTarget(), View->TerrainMaterial.Get(), Surface->GetComponentLocation());
        }
        TestTrue(TEXT("屋顶转为刚体"), House[10].Motion.IsValid() && House[10].Body.IsValid() &&
            House[10].Body->IsSimulatingPhysics());
        TestTrue(TEXT("地基保持静态"), House[0].Fixed());
        // 移开测试角色，观察失稳的梁和屋顶落到地板上。
        Walker->SetActorLocation(Wall.Floor.TransformPosition(FVector(0,2000,600)),false,nullptr,ETeleportType::TeleportPhysics);
        ClickButton(TEXT("Land"));
        const auto Target = Wall.Floor.GetLocation() + Up * 130;
        const auto Camera = Target + Wall.Pose().TransformVector(FVector(-850,470,350));
        PC->GetViewTarget()->SetActorLocationAndRotation(Camera, FRotationMatrix::MakeFromXZ(Target - Camera, Up).Rotator());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.45f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11 || !House[10].Body.IsValid()) return true;
        const auto Offset = House[10].Body->GetComponentLocation() - House[10].Pose().GetLocation();
        const double Fall = -Offset.Dot(House[10].Floor.GetUnitAxis(EAxis::Z));
        UE_LOG(LogTemp, Display, TEXT("Structure test: radial drop %.1f cm"), Fall);
        TestTrue(TEXT("屋顶朝球心下落"), Fall > 45 && Fall < 190);
        CaptureHome(TEXT("BuildFalling"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.7f));
    const auto Fallen = MakeShared<FVector>(FVector::ZeroVector);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Fallen]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11 || !House[10].Body.IsValid()) return true;
        *Fallen = House[10].Body->GetComponentLocation();
        const double Z = House[0].Floor.InverseTransformPosition(*Fallen).Z;
        UE_LOG(LogTemp, Display, TEXT("Structure test: roof above floor %.1f cm"), Z);
        TestTrue(TEXT("地板接住屋顶"), Z > 0 && Z < 150 && House[0].Fixed());
        CaptureHome(TEXT("BuildLanded"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("坍塌后返回"), ClickButton(TEXT("LeaveHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("坍塌后重进"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(WaitForHouse));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Fallen, PC]
    {
        const auto& House = State->GetHomePieces();
        TInlineComponentArray<UGHBuildingBox*> Remaining(PC->GetViewTarget());
        TestEqual(TEXT("已拆除的墙柱不会恢复"), Remaining.Num(),6);
        if (House.Num() == 11)
        {
            TestTrue(TEXT("落地姿态保留"), House[10].Body.IsValid() &&
                FVector::Dist(House[10].Body->GetComponentLocation(), *Fallen) < 60);
            auto View = PlanetView();
            auto* Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface"));
            if (!View || !Surface) return true;
            // 从四个位置向下开凿，覆盖地基下方的九个支点。
            const auto Center = Surface->GetComponentLocation();
            const auto& Floor = House[0].Floor;
            const auto Up = Floor.GetUnitAxis(EAxis::Z);
            TSet<FIntVector> Dirty;
            for (double X : {-130.,130.})
            for (double Y : {-130.,130.})
            {
                const auto P = Floor.TransformPosition(FVector(X,Y,0));
                Dirty.Append(State->HomeTerrain->Apply(GH::Planet::ETool::Tunnel,(P-Center)/100.,-Up));
            }
            View->InstallChunks(GH::Planet::BuildChunks(*State->HomeTerrain,Dirty.Array()));
            State->RefreshFootings(Center,Dirty.Array());
            TestTrue(TEXT("开挖掏空地基，地基失去锚定"), House[0].Contacts == 0 &&
                House[0].Motion.IsValid() && House[0].Body.IsValid() && House[0].Body->IsSimulatingPhysics());
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.6f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() == 11 && House[0].Body.IsValid())
        {
            const auto Drop = (House[0].Pose().GetLocation() - House[0].Body->GetComponentLocation()).Dot(
                House[0].Floor.GetUnitAxis(EAxis::Z));
            UE_LOG(LogTemp, Display, TEXT("Structure test: footing drop %.1f cm"), Drop);
            TestTrue(TEXT("地基真实落入坑中"), Drop > 60);
            // 独立的双柱试件，避开地面和之前的残件。用同质量的自由刚体横向撞击一根柱。
            auto View = PlanetView();
            auto* Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface"));
            if (!View || !Surface) return true;
            auto Floor = House[0].Floor;
            const auto Up = Floor.GetUnitAxis(EAxis::Z);
            Floor.AddToTranslation(Up * 2500);
            const auto Add = [State, Floor](EPart Kind, int32 Slot)
            {
                auto& Piece = State->HomePieces.AddDefaulted_GetRef();
                Piece.Kind = Kind;
                Piece.Slot = Slot;
                Piece.Floor = Floor;
            };
            Add(EPart::Foundation,0);
            Add(EPart::Post,0);
            Add(EPart::Post,2);
            Add(EPart::Roof,0);
            Add(EPart::Post,0);
            auto& Hammer = State->HomePieces.Last();
            Hammer.Motion = MakeShared<FMotion>();
            Hammer.Motion->Pose = Hammer.Pose();
            const auto Axis = Floor.GetUnitAxis(EAxis::X);
            Hammer.Motion->Pose.AddToTranslation(Axis * 250);
            Hammer.Motion->Velocity = Axis * -1100;
            View->Buildings.Sync(*PC->GetViewTarget(), View->TerrainMaterial.Get(), Surface->GetComponentLocation());
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.55f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Saved, Parts]
    {
        const auto& House = State->GetHomePieces();
        TestTrue(TEXT("刚体撞断立柱后，单柱承受不住屋顶，基座和另一根柱保持稳定"),
            House.Num() == 16 && House[11].Fixed() && House[12].Motion && House[13].Fixed() && House[14].Motion);
        TestTrue(TEXT("结束建筑测试"), ClickButton(TEXT("LeaveHome")));
        State->HomeTerrain = Saved;
        State->HomePieces = Parts;
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeTest, "GalaxyHaven.Chart.Home",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHomeTest::RunTest(const FString&)
{
    auto* World = GEngine->GameViewport->GetWorld();
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!State) return false;
    if (World->GetNetMode() != NM_Standalone)
    {
        return TestFalse(TEXT("联机不发布家园"), State->GetLocalHome().IsSet());
    }
    const auto& Home = State->GetLocalHome();
    if (!TestTrue(TEXT("单机提供 H1"), Home && Home->HomeSeed)) return false;
    TestEqual(TEXT("基准直径"), Home->DiameterM, 200);
    const GH::Planet::FHomeTerrain Field(*Home->HomeSeed, Home->DiameterM);
    TestTrue(TEXT("球心实心"), Field.Density(FIntVector::ZeroValue) < 0);
    TestTrue(TEXT("外部为空气"), Field.Density(FIntVector(120, 0, 0)) > 0);
    TestTrue(TEXT("岩洞内部"), Field.Density(FIntVector(84, 0, 10)) > 0);
    TestTrue(TEXT("洞底存在岩层"), Field.Density(FIntVector(74, 0, 10)) < 0);
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    auto Canvas = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
    if (!Canvas) return false;
    // 自动化使用独立的地形，离开后恢复玩家的修改。
    const auto SavedTerrain = State->HomeTerrain;
    const auto SavedPieces = MoveTemp(State->HomePieces);
    State->HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(Field);
    Canvas->SelectHome();
    auto* PC = World->GetFirstPlayerController();
    TWeakObjectPtr<AActor> Original = PC->GetViewTarget();
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeChart")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("点击进入家园"), ClickButton(TEXT("EnterHome")));
        TestTrue(TEXT("切换到家园场景"), FindWidget(FSlateApplication::Get().GetGameViewport().ToSharedRef(),
            TEXT("SGHPlanetView")).IsValid());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, Start = FPlatformTime::Seconds()]
    {
        if (!HasAnyErrors() && PC->GetViewTarget() == Original.Get() && FPlatformTime::Seconds() - Start < 25) return false;
        TInlineComponentArray<UDynamicMeshComponent*> Components(PC->GetViewTarget());
        double Volume = 0;
        for (auto* Surface : Components)
        {
            if (!Surface->ComponentHasTag(TEXT("HomeSurface"))) continue;
            const auto* Mesh = Surface->GetMesh();
            for (const int32 I : Mesh->TriangleIndicesItr())
            {
                Volume += Mesh->GetTriNormal(I).Dot(Mesh->GetTriCentroid(I)) * Mesh->GetTriArea(I) / 3e6;
            }
        }
        TestTrue(TEXT("表面朝外且体积对应百米半径"), Volume > 3.5e6 && Volume < 5e6);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(2));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeOrbit")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        const FVector Before = PC->GetViewTarget()->GetActorLocation();
        if (auto* Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface")))
        {
            FHitResult Hit;
            TestTrue(TEXT("相机向球心的射线命中岩土"), PC->GetWorld()->LineTraceSingleByChannel(Hit, Before,
                Surface->GetComponentLocation(), ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeTerrain), true)));
        }
        TestTrue(TEXT("点击岩洞视角"), ClickButton(TEXT("CaveView")));
        TestTrue(TEXT("观察距离变化"), FVector::Dist(Before, PC->GetViewTarget()->GetActorLocation()) > 10000);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.8f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeCave")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        auto& Slate = FSlateApplication::Get();
        auto Scene = FindWidget(Slate.GetGameViewport().ToSharedRef(), TEXT("SGHPlanetView"));
        if (!Scene) return true;
        auto Window = Slate.FindWidgetWindow(Scene.ToSharedRef());
        const auto& Geo = Scene->GetCachedGeometry();
        const auto P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        const auto Path = Slate.LocateWindowUnderMouse(P, {Window.ToSharedRef()});
        auto* Camera = PC->GetViewTarget();
        const FVector Before = Camera->GetActorLocation();
        const auto Event = [&](FVector2D Point, FKey Key, TSet<FKey> Keys, float Delta)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Point, P, Keys, Key, Delta, FModifierKeysState());
        };
        const auto Left = EKeys::LeftMouseButton;
        Slate.RoutePointerDownEvent(Path, Event(P, Left, {Left}, 0));
        Slate.RoutePointerMoveEvent(Path, Event(P + FVector2D(80, -55), EKeys::Invalid, {Left}, 0), false);
        Slate.RoutePointerUpEvent(Path, Event(P, Left, {}, 0));
        TestTrue(TEXT("拖动环绕"), FVector::Dist(Before, Camera->GetActorLocation()) > 100);
        const auto Moved = Camera->GetActorLocation();
        Slate.RouteMouseWheelOrGestureEvent(Path, Event(P, EKeys::MouseScrollUp, {}, 12));
        TestTrue(TEXT("滚轮拉近地表"), FVector::Dist(Moved, Camera->GetActorLocation()) > 3000);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeGround")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    const auto StartPoint = MakeShared<FVector>(FVector::ZeroVector);
    const auto Center = MakeShared<FVector>(FVector::ZeroVector);
    const TWeakObjectPtr<APawn> PreviousPawn = PC->GetPawn();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Center]
    {
        auto* Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface"));
        if (!Surface) return true;
        *Center = Surface->GetComponentLocation();
        TestTrue(TEXT("点击降落地表"), ClickButton(TEXT("Land")));
        TestNotNull(TEXT("已控制地表角色"), Cast<AGHPlanetCharacter>(PC->GetPawn()));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.65f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint, Center]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        const auto* Move = Walker->GetCharacterMovement();
        *StartPoint = Walker->GetActorLocation();
        const FVector Up = (*StartPoint - *Center).GetSafeNormal();
        TestTrue(TEXT("站稳地面"), Move->IsMovingOnGround());
        FHitResult Feet;
        const auto Fill = GH::Planet::ETool::Fill;
        TestTrue(TEXT("禁止向脚下填土"), Walker->TraceBrush(Fill, *StartPoint, -Up, Feet) ==
            GH::Planet::EBrushResult::Overlap && Walker->EditTerrain(Fill, *StartPoint, -Up).IsEmpty());
        TestTrue(TEXT("脚下指向球心"), Walker->GetActorUpVector().Dot(Up) > .999);
        TestTrue(TEXT("相机保持局部竖直"), PC->GetViewTarget()->GetActorUpVector().Dot(Up) > .9);
        CaptureHome(TEXT("HomeWalk"));
        SendWalkKey(EKeys::SpaceBar, true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.32f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint, Center]
    {
        SendWalkKey(EKeys::SpaceBar, false);
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        TestTrue(TEXT("沿半径向外起跳"), Walker->GetCharacterMovement()->IsFalling() &&
            FVector::Dist(Walker->GetActorLocation(), *Center) > FVector::Dist(*StartPoint, *Center) + 45);
        CaptureHome(TEXT("HomeJump"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.95f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        TestTrue(TEXT("跳跃后再次着地"), Walker->GetCharacterMovement()->IsMovingOnGround());
        SendWalkKey(EKeys::W, true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint, Center]
    {
        SendWalkKey(EKeys::W, false);
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        const FVector Up = (Walker->GetActorLocation() - *Center).GetSafeNormal();
        TestTrue(TEXT("按 W 移动超过三米"), FVector::Dist(*StartPoint, Walker->GetActorLocation()) > 300);
        TestTrue(TEXT("移动后重力仍指向球心"), Walker->GetCharacterMovement()->GetGravityDirection().Dot(Up) < -.99999);
        TestTrue(TEXT("角色随曲面转动"), Walker->GetActorUpVector().Dot(Up) > .999);
        CaptureHome(TEXT("HomeStride"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        TestTrue(TEXT("单击挖掘，移除原碰撞"), ClickBrush(*PC, GH::Planet::ETool::Dig, TEXT("Dig"), -.2));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        TestTrue(TEXT("单击填充，增加新碰撞"), ClickBrush(*PC, GH::Planet::ETool::Fill, TEXT("Fill"), .21));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    const auto Entrance = MakeShared<FHitResult>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Entrance]
    {
        TestTrue(TEXT("沿视线开凿并容纳角色胶囊"), ClickBrush(*PC, GH::Planet::ETool::Tunnel, TEXT("Tunnel"), -.04, &Entrance.Get()));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeEdits")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this] { TestTrue(TEXT("返回全景"), ClickButton(TEXT("Land"))); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this] { TestTrue(TEXT("继续行走"), ClickButton(TEXT("Land"))); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    // 在南半球的实际网格上复测，排除沿世界 Z 轴起跳或始终朝上的实现。
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Center]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        auto* Surface = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface"));
        if (!Walker || !Surface) return true;
        for (int32 I = 0; I < 16; ++I)
        {
            const FVector Up = FRotator(-72, 22.5 * I, 0).Vector();
            FHitResult Hit;
            if (!PC->GetWorld()->LineTraceSingleByChannel(Hit, *Center + Up * 12500, *Center, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(SouthLanding), true)) || Up.Dot(Hit.ImpactNormal) < .96) continue;
            Walker->GetCharacterMovement()->StopMovementImmediately();
            Walker->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
            Walker->SetActorLocationAndRotation(Hit.ImpactPoint + Up * 165,
                FRotationMatrix::MakeFromZX(Up, FVector::ForwardVector).Rotator(), false, nullptr, ETeleportType::TeleportPhysics);
            return true;
        }
        AddError(TEXT("南半球未找到测试落点"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.85f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        *StartPoint = Walker->GetActorLocation();
        TestTrue(TEXT("在南半球站稳"), Walker->GetCharacterMovement()->IsMovingOnGround() &&
            Walker->GetCharacterMovement()->GetGravityDirection().Z > .9 && Walker->GetActorUpVector().Z < -.9);
        SendWalkKey(EKeys::SpaceBar, true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint]
    {
        SendWalkKey(EKeys::SpaceBar, false);
        TestTrue(TEXT("南半球跳跃时世界 Z 减小"), PC->GetPawn() && PC->GetPawn()->GetActorLocation().Z < StartPoint->Z - 45);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.95f));
    // 在赤道搭建岩柱，切断中段。这里的重力沿世界 -X，能区分球形重力和默认 -Z。
    const auto Base = MakeShared<FVector>(FVector::ZeroVector);
    const auto Body = MakeShared<TWeakObjectPtr<UPrimitiveComponent>>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State, Center, Base]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        TestTrue(TEXT("南半球跳跃后落地"), Walker && Walker->GetCharacterMovement()->IsMovingOnGround());
        auto View = PlanetView();
        if (!View || !ClickButton(TEXT("Land"))) return true;
        auto& Field = *State->HomeTerrain;
        int32 X = 116;
        while (X > 50 && Field.Density(FIntVector(X,0,0)) >= 0) --X;
        *Base = FVector(X,0,0);
        TSet<FIntVector> Dirty;
        for (int32 I = 0; I <= 10; I += 2)
            Dirty.Append(Field.Apply(GH::Planet::ETool::Fill, *Base + FVector(I,0,0), FVector::ForwardVector));
        View->InstallChunks(GH::Planet::BuildChunks(Field, Dirty.Array()));
        const FVector Look = FVector(-.28,-1,0).GetSafeNormal();
        PC->GetViewTarget()->SetActorLocationAndRotation(*Center + *Base * 100 + FVector(1150,2000,0),
            FRotationMatrix::MakeFromXZ(Look, FVector::ForwardVector).Rotator());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("RockBefore")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Base, Body, StartPoint]
    {
        auto View = PlanetView();
        if (!View) return true;
        auto& Field = *State->HomeTerrain;
        const int32 Old = Field.Rocks().Num();
        auto Dirty = Field.Apply(GH::Planet::ETool::Tunnel, *Base + FVector(6,0,0), -FVector::ForwardVector);
        View->InstallChunks(GH::Planet::BuildChunks(Field, Dirty));
        if (!TestTrue(TEXT("断柱后生成岩块"), View->Rocks.Num() > Old)) return true;
        int32 Largest = Old;
        for (int32 I = Old + 1; I < View->Rocks.Num(); ++I)
            if (Field.Rocks()[I]->Cells.Num() > Field.Rocks()[Largest]->Cells.Num()) Largest = I;
        *Body = Cast<UPrimitiveComponent>(View->Rocks[Largest]->GetRootComponent());
        if (!TestTrue(TEXT("岩块启用物理模拟"), Body->IsValid() && Body->Get()->IsSimulatingPhysics())) return true;
        *StartPoint = Body->Get()->GetCenterOfMass();
        UE_LOG(LogTemp, Display, TEXT("Collapse: pieces=%d mass=%.0fkg start=%s"),
            View->Rocks.Num()-Old, Body->Get()->GetMass(), *StartPoint->ToString());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Body, StartPoint]
    {
        if (!Body->IsValid()) return true;
        const FVector Offset = Body->Get()->GetCenterOfMass() - *StartPoint;
        UE_LOG(LogTemp, Display, TEXT("Collapse: free fall=%s"), *Offset.ToString());
        TestTrue(TEXT("沿球心方向加速下落"), Offset.X < -60 && Offset.X > -220 && FMath::Abs(Offset.Z) < 10);
        CaptureHome(TEXT("RockFall"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(2.2f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Body, Base, Center]
    {
        if (!Body->IsValid()) return true;
        const FVector Position = (Body->Get()->GetCenterOfMass() - *Center) / 100;
        const double Height = Position.Size() - Base->X;
        UE_LOG(LogTemp, Display, TEXT("Collapse: height after impact=%.2fm"), Height);
        TestTrue(TEXT("地面接住岩块"), Height > -2 && Height < 7);
        CaptureHome(TEXT("RockLanded"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, PreviousPawn, Body, StartPoint]
    {
        if (Body->IsValid()) *StartPoint = Body->Get()->GetCenterOfMass();
        TestTrue(TEXT("点击返回"), ClickButton(TEXT("LeaveHome")));
        TestFalse(TEXT("离开后清理岩块刚体"), Body->IsValid());
        TestTrue(TEXT("恢复原角色"), PC->GetPawn() == PreviousPawn.Get());
        TestTrue(TEXT("恢复原视角"), PC->GetViewTarget() == Original.Get());
        auto Restored = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
        TestTrue(TEXT("保留选择"), Restored && Restored->Selected().HomeSeed.IsSet());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("重新进入家园"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, Entrance, State, SavedTerrain, SavedPieces, StartPoint, Start = FPlatformTime::Seconds()]
    {
        if (PC->GetViewTarget() == Original.Get() && FPlatformTime::Seconds() - Start < 60) return false;
        const auto Aim = (Entrance->ImpactPoint - Entrance->TraceStart).GetSafeNormal();
        TestTrue(TEXT("重新进入后洞口仍然畅通"), PC->GetViewTarget() != Original.Get() && Entrance->bBlockingHit &&
            !PC->GetWorld()->LineTraceTestByChannel(Entrance->TraceStart, Entrance->ImpactPoint + Aim * 500,
                ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeRevisit), true, PC->GetPawn())));
        bool bRestored = false;
        if (auto View = PlanetView())
            for (const auto& Actor : View->Rocks)
                bRestored |= FVector::Dist(CastChecked<UPrimitiveComponent>(Actor->GetRootComponent())->GetCenterOfMass(), *StartPoint) < 80;
        TestTrue(TEXT("再次进入时岩块保留坍塌后的位置"), bRestored);
        TestTrue(TEXT("离开测试家园"), ClickButton(TEXT("LeaveHome")));
        State->HomeTerrain = SavedTerrain;
        State->HomePieces = SavedPieces;
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    return true;
}
#endif
