#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Layout/SScaleBox.h"

// 覆盖可用区域，只有窗口本身接收命中。标题栏空白处拖动，按钮和物品格先处理自己的事件。
class SGHMovableWindow : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHMovableWindow) : _TitleHeight(40), _Right(false) {}
        SLATE_DEFAULT_SLOT(FArguments, Content)
        SLATE_ARGUMENT(float, TitleHeight)
        SLATE_ARGUMENT(bool, Right)
        SLATE_ARGUMENT(TSharedPtr<FVector2D>, SavedOffset)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Title = Args._TitleHeight;
        bRight = Args._Right;
        SavedOffset = Args._SavedOffset;
        Body = Args._Content.Widget;
        SetVisibility(EVisibility::SelfHitTestInvisible);
        ChildSlot.Padding(8,32)
        [
            SAssignNew(ScaleBox,SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
            .HAlign(bRight ? HAlign_Right : HAlign_Center).VAlign(VAlign_Center)
            .Visibility(EVisibility::SelfHitTestInvisible)
            [Body.ToSharedRef()]
        ];
        if (SavedOffset)
        {
            Offset = *SavedOffset;
            ScaleBox->SetRenderTransform(FSlateRenderTransform(FVector2f(Offset)));
        }
    }

    bool Contains(FVector2D Screen) const { return Body->GetCachedGeometry().IsUnderLocation(Screen); }

    virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
    {
        const auto P = Event.GetScreenSpacePosition();
        if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !Contains(P) ||
            Body->GetCachedGeometry().AbsoluteToLocal(P).Y > Title) return FReply::Unhandled();
        Grab = Geo.AbsoluteToLocal(P) - Offset;
        return FReply::Handled().CaptureMouse(SharedThis(this));
    }

    virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
    {
        if (!HasMouseCapture()) return FReply::Unhandled();
        Apply(Geo,Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()) - Grab);
        return FReply::Handled();
    }

    virtual FReply OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event) override
    {
        if (!HasMouseCapture() || Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        Apply(Geo,Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()) - Grab);
        return FReply::Handled().ReleaseMouseCapture();
    }

    virtual void Tick(const FGeometry& Geo, double, float) override
    {
        // 改分辨率或切换 DPI 时也将窗口收回到可视区域。
        if (!Offset.IsNearlyZero()) Apply(Geo,Offset);
    }

private:
    void Apply(const FGeometry& Geo, FVector2D Next)
    {
        const FVector2D Room = FVector2D(Geo.GetLocalSize()) - FVector2D(16,16);
        const FVector2D Size = Body->GetDesiredSize();
        if (Size.X <= 0 || Size.Y <= 0) return;
        const double Scale = FMath::Clamp(FMath::Min(Room.X / Size.X,(Room.Y - 48.) / Size.Y),0.,1.);
        const FVector2D Free = (Room - Scale * Size).ComponentMax(FVector2D::ZeroVector);
        const FVector2D Base(Free.X * (bRight ? 1. : .5),Free.Y * .5);
        Next = Next.ComponentMax(-Base).ComponentMin(Free - Base);
        if (Offset.Equals(Next,.01)) return;
        Offset = Next;
        if (SavedOffset) *SavedOffset = Offset;
        ScaleBox->SetRenderTransform(FSlateRenderTransform(FVector2f(Offset)));
    }
    TSharedPtr<SScaleBox> ScaleBox;
    TSharedPtr<FVector2D> SavedOffset;
    TSharedPtr<SWidget> Body;
    FVector2D Grab = FVector2D::ZeroVector;
    FVector2D Offset = FVector2D::ZeroVector;
    float Title = 40;
    bool bRight = false;
};
