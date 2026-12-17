#include "Galaxy/SGHGalaxyCanvas.h"

#if WITH_DEV_AUTOMATION_TESTS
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
    TSharedPtr<SGHGalaxyCanvas> FindChart(const TSharedRef<SWidget>& Widget)
    {
        if (Widget->GetType() == TEXT("SGHGalaxyCanvas"))
        {
            return StaticCastSharedRef<SGHGalaxyCanvas>(Widget);
        }
        auto* Children = Widget->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
        {
            if (auto Found = FindChart(Children->GetChildAt(I))) return Found;
        }
        return nullptr;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHChartMouseTest, "GalaxyHaven.Chart.Mouse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHChartMouseTest::RunTest(const FString&)
{
    auto& Slate = FSlateApplication::Get();
    auto Viewport = Slate.GetGameViewport();
    auto Canvas = Viewport ? FindChart(Viewport.ToSharedRef()) : nullptr;
    if (!Canvas)
    {
        AddError(TEXT("未找到当前游戏视口中的星图"));
        return false;
    }
    const auto* State = GEngine->GameViewport->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || State->GetChart().Planets.Num() != 25)
    {
        AddError(TEXT("公共星图尚未就绪"));
        return false;
    }
    Canvas->ResetView();
    const auto Geometry = Canvas->GetCachedGeometry();
    const FVector2f Size(Geometry.GetLocalSize());
    const auto& First = State->GetChart().Planets[1];
    const auto Star = FGHStarView().Project(First.Position, Size);
    const auto Center = Size * .5f;
    const auto Left = EKeys::LeftMouseButton;
    const auto Window = Slate.FindWidgetWindow(Canvas.ToSharedRef());
    if (!Window) return false;
    const auto PathAt = [&](FVector2f Point)
    {
        return Slate.LocateWindowUnderMouse(Geometry.LocalToAbsolute(Point), {Window.ToSharedRef()});
    };
    if (!PathAt(Star).ContainsWidget(Canvas.Get()))
    {
        AddError(TEXT("首站未命中星图画布"));
        return false;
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
    return true;
}
#endif
