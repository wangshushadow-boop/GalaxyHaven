#include "UI/Galaxy/SGHGalaxyCanvas.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "UI/GHUIDrawing.h"
#include "Styling/CoreStyle.h"

void SGHGalaxyCanvas::Construct(const FArguments& Args, const FGHGalaxyChart& InChart)
{
    Chart = InChart;
    ActiveIndex = Chart.Planets.IndexOfByPredicate([this](const auto& P) { return P.Id == Chart.Generation.PlanetId; });
    SelectionChanged = Args._OnSelectionChanged;
    SetClipping(EWidgetClipping::ClipToBounds);
    SetCursor(EMouseCursor::GrabHand);
    Sky.MakeSky(Chart, Background);
    Sprites.SetNum(Chart.Planets.Num());
    for (int32 I = 0; I < Sprites.Num(); ++I)
    {
        Sprites[I].MakePlanet(Chart.Planets[I]);
    }
}

// 开星和战区变更只更新对应节点。保留选中项、相机和已生成的星球贴图。
void SGHGalaxyCanvas::RefreshSites(const FGHGalaxyChart& Latest)
{
    const int32 Count = Latest.Planets.Num();
    if (Latest.Seed != Chart.Seed || Count + Latest.Homes.Num() != Chart.Planets.Num()) return;
    bool bSelected = false;
    for (int32 I = 0; I < Chart.Planets.Num(); ++I)
    {
        auto& Current = Chart.Planets[I];
        const auto& Node = I < Count ? Latest.Planets[I] : Latest.Homes[I - Count];
        if (Current.Id != Node.Id || (Current.DiameterM == Node.DiameterM && Current.Resources == Node.Resources &&
            Current.FrontierPhase == Node.FrontierPhase && Current.Occupier == Node.Occupier)) continue;
        Current = Node;
        Invalidate(EInvalidateWidgetReason::Paint);
        bSelected |= I == View.Selected;
    }
    if (bSelected) SelectionChanged.ExecuteIfBound();
}

FString SGHGalaxyCanvas::Route() const
{
    TArray<FString> Stops;
    for (int32 I = View.Selected; Chart.Planets.IsValidIndex(I); I = Chart.Planets[I].Previous)
    {
        Stops.Insert(Chart.Planets[I].Name, 0);
    }
    return FString::Join(Stops, TEXT(" → "));
}

int32 SGHGalaxyCanvas::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
    using namespace GH::StarArt;
    const FVector2f Size(Geometry.GetLocalSize());
    const auto At = [&](int32 I) { return View.Camera.Project(Chart.Planets[I].Position, Size); };
    const auto Box = [&](int32 Z, FVector2f Center, FVector2f Extent, const FSlateBrush* Brush, FLinearColor Ink)
    {
        FSlateDrawElement::MakeBox(Out, Layer + Z,
            Geometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Center - Extent * .5f)),
            Brush, ESlateDrawEffect::None, Ink);
    };
    const auto Line = [&](int32 Z, TArray<FVector2f> Points, FLinearColor Ink, float Width)
    {
        FSlateDrawElement::MakeLines(Out, Layer + Z, Geometry.ToPaintGeometry(), MoveTemp(Points),
                                     ESlateDrawEffect::None, Ink, true, Width);
    };
    const auto Ring = [&](int32 Z, FVector2f Center, float Radius, FLinearColor Ink, int32 Count)
    {
        Line(Z, GH::UI::RingPoints(Center, Radius, Count), Ink, 1.15f);
    };

    const float R = View.Camera.Radius(Size);
    Box(0, Size * .5f, Size, &Background.Brush, FLinearColor::White);
    Box(1, At(0), FVector2f(R * 2), &Sky.Brush, FLinearColor::White);
    for (int32 J = 1; J <= 4; ++J)
    {
        Ring(1, At(0), R * J * .25f, FLinearColor(.16f, .33f, .52f, .16f), 128);
    }

    TSet<int32> Path;
    for (int32 I = View.Selected; Chart.Planets.IsValidIndex(I); I = Chart.Planets[I].Previous)
    {
        Path.Add(I);
    }
    for (int32 I = 1; I < Chart.Planets.Num(); ++I)
    {
        const auto& Planet = Chart.Planets[I];
        if (!Chart.Planets.IsValidIndex(Planet.Previous)) continue;
        TArray<FVector2f> Points;
        for (int32 J = 0; J <= 24; ++J)
        {
            const auto P = RoutePoint(Chart.Planets[Planet.Previous].Position, Planet.Position,
                                      Planet.Previous == 0, J / 24.f);
            Points.Add(View.Camera.Project(P, Size));
        }
        const bool bPath = Path.Contains(I);
        Line(2, MoveTemp(Points), Tint(Planet).CopyWithNewOpacity(bPath ? 1.f : .68f), bPath ? 2.6f : 1.5f);
    }

    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    static const FSlateRoundedBoxBrush Label(FLinearColor::White, 5.f);
    // 缩放和窗口变化都会改变可放置文字的空间。先保留星体位置，再优先布置选中项。
    TArray<FBox2f,TInlineAllocator<64>> Occupied;
    const auto Radius = [&](int32 I)
    {
        const auto& Planet = Chart.Planets[I];
        return I == 0 ? 23.f : Planet.bHome ? 13.f : 12.f * FMath::Sqrt(Planet.DiameterM / 500.f);
    };
    for (int32 I = 0; I < Chart.Planets.Num(); ++I)
    {
        // 星体纹理的外沿是透明光晕，文字避开可见球体即可。
        const FVector2f Extent(Radius(I) * .72f);
        Occupied.Emplace(At(I)-Extent,At(I)+Extent);
    }
    for (int32 Index = 0; Index < Chart.Planets.Num(); ++Index)
    {
        const int32 I = Index == 0 ? View.Selected : Index == View.Selected ? 0 : Index;
        const auto& Planet = Chart.Planets[I];
        const bool bSelected = I == View.Selected;
        const bool bHot = I == Hovered || bSelected;
        const auto Ink = Tint(Planet);
        const FVector2f P = At(I);
        const float Half = Radius(I);
        if (P.X < -60 || P.Y < -55 || P.X > Size.X + 60 || P.Y > Size.Y + 55) continue;
        Box(3, P, FVector2f(Half * 2), &Sprites[I].Brush, FLinearColor::White);
        if (Planet.bFrontier)
        {
            const FLinearColor Beacon = !Planet.Occupier.IsEmpty() ? FLinearColor(FColor(255, 196, 62)) :
                Planet.FrontierPhase == EGHFrontierPhase::Duel ? FLinearColor(FColor(255, 76, 66)) : Ink;
            Ring(4, P, Half + 3.f, Beacon, 48);
        }
        if (bHot || I == ActiveIndex)
        {
            Ring(4, P, Half + 2, Ink, 48);
            if (bSelected) Ring(4, P, Half + 6, Ink.CopyWithNewOpacity(.4f), 48);
        }

        // 缩小后优先显示主星、当前地表、选中星和指针下的星球。
        if (!bHot && I != ActiveIndex && I != 0 && R < 250.f) continue;
        const auto Font = FCoreStyle::GetDefaultFontStyle(bHot ? "Bold" : "Regular", bHot ? 13 : 11);
        const FVector2f TextSize(Measure->Measure(Planet.Name, Font));
        const FVector2f Extent = (TextSize + FVector2f(9,3)) * .5f;
        const float Gap = Half * .8f + (bHot ? 7.f : 2.f);
        const FVector2f Y(0, Gap + Extent.Y), X(Gap + Extent.X, 0);
        for (const FVector2f Offset : {Y,-Y,X,-X,Y-X*.55f,Y+X*.55f,-Y-X*.55f,-Y+X*.55f})
        {
            const auto Position = P + Offset;
            const FBox2f Bounds(Position - Extent, Position + Extent);
            if (Bounds.Min.X < 0 || Bounds.Min.Y < 0 || Bounds.Max.X > Size.X || Bounds.Max.Y > Size.Y) continue;
            if (Occupied.ContainsByPredicate([&](const FBox2f& BoxArea) { return BoxArea.Intersect(Bounds); })) continue;
            Occupied.Add(Bounds);
            Box(5, Position, Extent * 2, &Label, FLinearColor(.002f, .005f, .013f, .86f));
            FSlateDrawElement::MakeText(Out, Layer + 6,
                Geometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(Position - TextSize * .5f)),
                Planet.Name, Font, ESlateDrawEffect::None, bHot ? Ink : FLinearColor(.75f, .84f, .94f));
            break;
        }
    }
    return Layer + 6;
}

FReply SGHGalaxyCanvas::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Mouse)
{
    const FVector2f Point(Geometry.AbsoluteToLocal(Mouse.GetScreenSpacePosition()));
    const FVector2f Size(Geometry.GetLocalSize());
    View.Camera.ZoomAt(Mouse.GetWheelDelta(), Point, Size);
    Hovered = View.Hit(Chart, Point, Size);
    Invalidate(EInvalidateWidgetReason::Paint);
    return FReply::Handled();
}

FReply SGHGalaxyCanvas::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Mouse)
{
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    LastPoint = PressPoint = FVector2f(Geometry.AbsoluteToLocal(Mouse.GetScreenSpacePosition()));
    bDragging = false;
    return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply SGHGalaxyCanvas::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Mouse)
{
    const FVector2f Point(Geometry.AbsoluteToLocal(Mouse.GetScreenSpacePosition()));
    const FVector2f Size(Geometry.GetLocalSize());
    if (HasMouseCapture())
    {
        bDragging |= (Point - PressPoint).SizeSquared() > 16.f;
        if (bDragging)
        {
            View.Camera.Pan(Point - LastPoint, Size);
            LastPoint = Point;
            Invalidate(EInvalidateWidgetReason::Paint);
        }
    }
    const int32 Hit = bDragging ? INDEX_NONE : View.Hit(Chart, Point, Size);
    if (Hovered != Hit)
    {
        Hovered = Hit;
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    SetCursor(bDragging ? EMouseCursor::GrabHandClosed : Hit == INDEX_NONE ? EMouseCursor::GrabHand : EMouseCursor::Hand);
    return FReply::Handled();
}

FReply SGHGalaxyCanvas::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Mouse)
{
    if (!HasMouseCapture() || Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    const FVector2f Point(Geometry.AbsoluteToLocal(Mouse.GetScreenSpacePosition()));
    if (!bDragging && (Point - PressPoint).SizeSquared() <= 16.f)
    {
        const int32 Hit = View.Hit(Chart, Point, FVector2f(Geometry.GetLocalSize()));
        if (Hit != INDEX_NONE && Hit != View.Selected)
        {
            View.Selected = Hit;
            SelectionChanged.ExecuteIfBound();
            Invalidate(EInvalidateWidgetReason::Paint);
        }
    }
    return FReply::Handled().ReleaseMouseCapture();
}

void SGHGalaxyCanvas::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    bDragging = false;
    SetCursor(EMouseCursor::GrabHand);
}

void SGHGalaxyCanvas::OnMouseLeave(const FPointerEvent& Mouse)
{
    SLeafWidget::OnMouseLeave(Mouse);
    Hovered = INDEX_NONE;
    Invalidate(EInvalidateWidgetReason::Paint);
}

FReply SGHGalaxyCanvas::ResetView()
{
    View.Camera.Reset();
    Hovered = INDEX_NONE;
    Invalidate(EInvalidateWidgetReason::Paint);
    return FReply::Handled();
}

FReply SGHGalaxyCanvas::CenterSelection()
{
    View.Camera.Center(Selected().Position);
    Hovered = INDEX_NONE;
    Invalidate(EInvalidateWidgetReason::Paint);
    return FReply::Handled();
}

FReply SGHGalaxyCanvas::SelectHome()
{
    return SelectPlanet(Chart.Generation.PlanetId);
}

FReply SGHGalaxyCanvas::SelectPlanet(const FString& Id)
{
    const int32 Index = Chart.Planets.IndexOfByPredicate([&](const auto& P){ return P.Id == Id; });
    if (Index != INDEX_NONE)
    {
        View.Selected = Index;
        SelectionChanged.ExecuteIfBound();
        ResetView();
    }
    return FReply::Handled();
}
