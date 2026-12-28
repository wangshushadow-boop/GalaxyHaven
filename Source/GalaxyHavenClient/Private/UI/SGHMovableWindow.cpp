#include "UI/SGHMovableWindow.h"
#include "UI/GHUIStyle.h"
#include "UI/GHUILayout.h"
#include "Layout/ArrangedChildren.h"
#include "Settings/GHPlayerSettings.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    constexpr float GripSize = 15.f;

    // 布局与鼠标共用同一坐标系。先适配小屏，再应用玩家的等比缩放。
    struct FWindowSpace
    {
        FVector2D Room, Size;
        double Fit;

        FWindowSpace(const FGeometry& Geo, const FMargin& Inset, float Slack, const SWidget& Body)
            : Room(FVector2D(Geo.GetLocalSize()) - FVector2D(Inset.GetDesiredSize())),
              Size(Body.GetDesiredSize()),
              Fit(GH::UI::FitScale(Room - FVector2D(0,Slack), Size)) {}

        double Scale(float Zoom) const { return FMath::Min(Fit,FMath::Min(1.,Fit)*Zoom); }
        FVector2D Travel(float Zoom) const { return (Room - Size*Scale(Zoom)).ComponentMax(FVector2D::ZeroVector); }
    };
}

void SGHMovableWindow::Construct(const FArguments& Args, UGHPlayerSettings* InSettings, FName InId)
{
    Settings = InSettings;
    Id = InId;
    Default.Position = Args._Anchor;
    Inset = Args._Inset;
    VerticalSlack = Args._VerticalSlack;
    TitleHeight = Args._TitleHeight;
    bBlockClicks = Args._BlockClicks;
    SetVisibility(EVisibility::SelfHitTestInvisible);
    if (!InSettings)
    {
        ChildSlot[Args._Content.Widget];
        return;
    }

    using namespace GH::UIStyle;
    static const FSlateRoundedBoxBrush Shell(FLinearColor(FColor(6,24,39,250)),12.f,Cyan.CopyWithNewOpacity(.62f),1.f);
    ChildSlot
    [
        SNew(SOverlay)
        + SOverlay::Slot()
        [
            SNew(SBorder).BorderImage(&Shell).Padding(0)
            .BorderBackgroundColor_Lambda([this]() -> FSlateColor
            {
                return FLinearColor::White.CopyWithNewOpacity(Settings.IsValid() ?
                    float(Settings->Get(GH::Options::EId::WindowAlpha)) : 1.f);
            })
            [Args._Content.Widget]
        ]
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
        [
            SNew(SBox).WidthOverride(GripSize).HeightOverride(GripSize)
            .Visibility_Lambda([this]
            {
                return Settings.IsValid() && !Settings->On(GH::Options::EId::LockWindows)
                    ? EVisibility::Visible : EVisibility::Collapsed;
            })
            [SNew(STextBlock).Text(INVTEXT("◢")).ColorAndOpacity(Cyan).Font(FCoreStyle::GetDefaultFontStyle("Bold",9))]
        ]
    ];
}

TSharedRef<SWidget> SGHMovableWindow::TitleBar(const TSharedRef<SWidget>& Content, FOnClicked Close,
    FName CloseTag, const FText& CloseLabel)
{
    using namespace GH::UIStyle;
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().VAlign(VAlign_Center)[Content]
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [
            SNew(SButton).Tag(CloseTag).ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false).Cursor(EMouseCursor::Hand)
            .ForegroundColor(Cyan).ButtonColorAndOpacity(Panel).ContentPadding(FMargin(8,3))
            .Text(CloseLabel).OnClicked(MoveTemp(Close))
        ];
}

SGHMovableWindow::FLayout SGHMovableWindow::Layout() const
{
    if (Handle != EHandle::None) return Pending;
    if (const auto* Saved = Settings.IsValid() ? Settings->WindowLayout(Id) : nullptr) return *Saved;
    return Default;
}

void SGHMovableWindow::OnArrangeChildren(const FGeometry& Geo, FArrangedChildren& Children) const
{
    const auto& Body = ChildSlot.GetWidget();
    const FWindowSpace Space(Geo,Inset,VerticalSlack,*Body);
    if (Space.Fit <= 0) return;
    const auto Current = Layout();
    const auto Origin = FVector2D(Inset.Left,Inset.Top) + Space.Travel(Current.Scale)*Current.Position;
    Children.AddWidget(Geo.MakeChild(Body,Space.Size,FSlateLayoutTransform(float(Space.Scale(Current.Scale)),FVector2f(Origin))));
}

bool SGHMovableWindow::Contains(FVector2D Screen) const
{
    // 拖出泥土时背包会暂时隐藏，仍需按隐藏前的窗口范围判断拖动位置。
    return ChildSlot.GetWidget()->GetTickSpaceGeometry().IsUnderLocation(Screen);
}

SGHMovableWindow::EHandle SGHMovableWindow::HandleAt(FVector2D Screen) const
{
    if (!Contains(Screen) || (Settings.IsValid() && Settings->On(GH::Options::EId::LockWindows))) return EHandle::None;
    const auto& Geo = ChildSlot.GetWidget()->GetTickSpaceGeometry();
    const FVector2D Point = Geo.AbsoluteToLocal(Screen);
    const auto Corner = FVector2D(Geo.GetLocalSize()) - Point;
    if (Settings.IsValid() && Corner.X <= GripSize && Corner.Y <= GripSize) return EHandle::Corner;
    return Point.Y <= TitleHeight ? EHandle::Title : EHandle::None;
}

FCursorReply SGHMovableWindow::OnCursorQuery(const FGeometry&, const FPointerEvent& Event) const
{
    const auto Part = Handle == EHandle::None ? HandleAt(Event.GetScreenSpacePosition()) : Handle;
    if (Part == EHandle::Corner) return FCursorReply::Cursor(EMouseCursor::ResizeSouthEast);
    if (Part == EHandle::Title) return FCursorReply::Cursor(EMouseCursor::CardinalCross);
    return FCursorReply::Unhandled();
}

FReply SGHMovableWindow::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
{
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        const auto Part = HandleAt(Event.GetScreenSpacePosition());
        if (Part != EHandle::None)
        {
            Start = Pending = Layout();
            Press = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
            Handle = Part;
            return FReply::Handled().CaptureMouse(SharedThis(this));
        }
    }
    return bBlockClicks ? FReply::Handled() : FReply::Unhandled();
}

FReply SGHMovableWindow::OnMouseButtonDoubleClick(const FGeometry&, const FPointerEvent&)
{
    return bBlockClicks ? FReply::Handled() : FReply::Unhandled();
}

void SGHMovableWindow::Drag(const FGeometry& Geo, FVector2D Screen)
{
    const FWindowSpace Space(Geo,Inset,VerticalSlack,*ChildSlot.GetWidget());
    if (Space.Fit <= 0 || Space.Size.IsNearlyZero()) return;
    const auto Delta = FVector2D(Geo.AbsoluteToLocal(Screen)) - Press;
    Invalidate(EInvalidateWidgetReason::Layout);
    Pending = Start;
    if (Delta.IsNearlyZero()) return;
    auto Origin = Space.Travel(Start.Scale)*Start.Position;
    if (Handle == EHandle::Title) Origin += Delta;
    else
    {
        // 将鼠标位移投影到窗口对角线，固定左上角，触边时收回。
        const auto Base = Space.Size*FMath::Min(1.,Space.Fit);
        const float Limit = FMath::Clamp(float(Space.Fit),1.f,FLayout::MaxScale);
        Pending.Scale = FMath::Clamp(FMath::Min(Start.Scale,Limit) +
            float(FVector2D::DotProduct(Delta,Base)/Base.SizeSquared()),FLayout::MinScale,Limit);
    }
    const auto Travel = Space.Travel(Pending.Scale);
    Pending.Position.X = Travel.X > .01 ? FMath::Clamp(Origin.X/Travel.X,0.,1.) : Start.Position.X;
    Pending.Position.Y = Travel.Y > .01 ? FMath::Clamp(Origin.Y/Travel.Y,0.,1.) : Start.Position.Y;
}

FReply SGHMovableWindow::OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
{
    if (Handle == EHandle::None) return FReply::Unhandled();
    Drag(Geo,Event.GetScreenSpacePosition());
    return FReply::Handled();
}

FReply SGHMovableWindow::OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event)
{
    if (Handle == EHandle::None || Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    Drag(Geo,Event.GetScreenSpacePosition());
    Handle = EHandle::None;
    if (!Pending.Position.Equals(Start.Position) || Pending.Scale != Start.Scale)
    {
        if (Settings.IsValid()) Settings->SetWindowLayout(Id,Pending);
        else Default = Pending;
    }
    return FReply::Handled().ReleaseMouseCapture();
}

void SGHMovableWindow::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    Handle = EHandle::None;
    Invalidate(EInvalidateWidgetReason::Layout);
}
