#pragma once

#include "UI/Galaxy/GHStarView.h"
#include "UI/Galaxy/GHStarArt.h"
#include "Widgets/SLeafWidget.h"

class SGHGalaxyCanvas : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SGHGalaxyCanvas) {}
        SLATE_EVENT(FSimpleDelegate, OnSelectionChanged)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, const FGHGalaxyChart& InChart);
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(320, 320); }
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
                          int32, const FWidgetStyle&, bool) const override;
    virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
    virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
    virtual void OnMouseLeave(const FPointerEvent&) override;

    FReply ResetView();
    FReply CenterSelection();
    FReply SelectHome();
    FReply SelectPlanet(const FString& Id);
    bool HasSelection() const { return Chart.Planets.IsValidIndex(View.Selected); }
    bool IsActiveSelected() const { return HasSelection() && View.Selected == ActiveIndex; }
    int32 ZoomPercent() const { return FMath::RoundToInt(View.Camera.Magnification() * 100); }
    const FGHChartPlanet& Selected() const { return Chart.Planets[View.Selected]; }
    const FSlateBrush* Portrait() const { return &Sprites[View.Selected].Brush; }
    void RefreshSites(const FGHGalaxyChart& Latest);
    FString Route() const;

private:
    FGHGalaxyChart Chart;
    FGHStarView View;
    GH::StarArt::FSprite Background;
    GH::StarArt::FSprite Sky;
    TArray<GH::StarArt::FSprite> Sprites;
    FSimpleDelegate SelectionChanged;
    int32 ActiveIndex = INDEX_NONE;
    int32 Hovered = INDEX_NONE;
    FVector2f PressPoint = FVector2f::ZeroVector;
    FVector2f LastPoint = FVector2f::ZeroVector;
    bool bDragging = false;
};
