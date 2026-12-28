#include "UI/Surface/SGHPlanetView.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UI/Building/GHBuildText.h"
#include "UI/GHUIStyle.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Camera/GHCameraProjection.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "UI/GHUIDrawing.h"

int32 SGHPlanetView::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
    if (Camera.Suspended()) return Layer;
    DrawInstruments(Geo, Out, Layer);
    if (Camera.OnSurface() && Walker.IsValid())
    {
        const auto Projection = Camera.Projection(&Geo);
        if (Projection && bNetworkPlayer && !Modes.PanelOpen() && !Modes.Building())
        {
            DrawWildlife(Projection, Geo, Out, Layer + 1);
            DrawImpacts(Projection, Geo, Out, Layer + 2);
        }
        if (Projection && (!Modes.BagOpen() || EntryDrag().Pulling()))
            DrawTarget(Projection, Geo, Out, Layer + 3);
    }
    return SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer + 10, Style, Enabled);
}

void SGHPlanetView::DrawWildlife(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_DrawWildlife);
    using namespace GH::UIStyle;
    const bool bRanged = GH::Planet::IsRanged(Walker->HeldItem());
    const auto* Locked = LockedTarget.Get();
    const AGHWildBeast* Selected;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_WildlifeSelection);
        Selected = Locked ? Cast<AGHWildBeast>(Locked) :
            bRanged ? Cast<AGHWildBeast>(BowTarget.Get()) : AGHWildBeast::Nearest(*Walker.Get());
    }
    constexpr double LabelHeightCm = 135.;
    // 只标记 Q 锁定的目标。野怪的双箭头紧贴血条下沿，训练兽没有血条，直接指向头顶。
    if (Locked && Locked->Health() > 0 && Locked->Encounter() == LockedEncounter)
    {
        FVector2f Tip;
        const bool bHasLabel = Selected != nullptr;
        const FVector Point = Locked->GetActorLocation() + Locked->GetActorUpVector() * (bHasLabel ? LabelHeightCm : 90.);
        if (Projection.Project(Point, Tip))
        {
            // 近身时头顶可能超出画面，将标识留在罗盘下方。
            Tip.Y = FMath::Max(108.f, Tip.Y + (bHasLabel ? 28.f : 0.f));
            const auto Chevron = [&](FVector2f Bottom, FLinearColor Tint)
            {
                TArray<FVector2f> Points{Bottom + FVector2f(-14,-9), Bottom, Bottom + FVector2f(14,-9)};
                FSlateDrawElement::MakeLines(Out,Layer+3,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,Ink,true,8.f);
                FSlateDrawElement::MakeLines(Out,Layer+4,Geo.ToPaintGeometry(),MoveTemp(Points),ESlateDrawEffect::None,Tint,true,4.f);
            };
            Chevron(Tip - FVector2f(0,10), Light);
            Chevron(Tip, Cyan);
        }
    }
    const auto Font = FCoreStyle::GetDefaultFontStyle("Bold",10);
    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_WildlifeTraversal);
    for (auto* Beast : TActorRange<AGHWildBeast>(Walker->GetWorld()))
    {
        const FVector P = Beast->GetActorLocation();
        // 保留近处威胁的标签，远处仅显示实际出箭射线首先碰到的野兽。
        if (Beast != Selected && FVector::DistSquared(P, Walker->GetActorLocation()) > FMath::Square(1600.)) continue;
        FVector2f Center;
        if (!Projection.Project(P + Beast->GetActorUpVector() * LabelHeightCm, Center)) continue;
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_WildlifeOcclusion);
            if (Walker->GetWorld()->LineTraceTestByChannel(Projection.Eye, P, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(WildLabel), true, Walker.Get()))) continue;
        }
        TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_WildlifeLabel);
        const bool bThreat = Beast->Target() == Walker.Get();
        const bool bWarn = Beast->Phase() == EGHWildPhase::Windup;
        const FLinearColor Color = bWarn ? Alert : Beast == Selected ? Cyan : Gold;
        const auto Box = [&](float X, float Y, float W, float H, FLinearColor Tint)
        {
            FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(W,H),
                FSlateLayoutTransform(Center + FVector2f(X,Y))), FCoreStyle::Get().GetBrush("WhiteBrush"),
                ESlateDrawEffect::None, Tint);
        };
        FString ActionHint;
        const auto KeyHint = [this,&ActionHint](const FText& Text)
        {
            ActionHint = Preferences->Hint(Text,true).ToString();
            return *ActionHint;
        };
        const TCHAR* Label = !Beast->Health() ? TEXT("已击杀") :
            bWarn ? (bThreat ? KeyHint(INVTEXT("即将扑咬！Ctrl 翻滚")) : TEXT("准备扑咬")) :
            Beast->Phase() == EGHWildPhase::Return ? TEXT("返回领地") :
            Beast == Locked ? TEXT("已锁定") :
            Beast == Selected && bRanged ? TEXT("射击目标") :
            Beast == Selected ? KeyHint(GH::Planet::CanMelee(Walker->HeldItem()) ? INVTEXT("左键攻击") : INVTEXT("X 收起工具")) :
            bThreat ? TEXT("追击中") : TEXT("");
        const auto* Species = Beast->Definition();
        const FString Info = FString::Printf(TEXT("%s %s   %d/%d"), Species ? *Species->Label : TEXT("野怪"),
            Label, Beast->Health(), Beast->HealthLimit());
        const float Half = FMath::Max(60.f, float(Measure->Measure(Info, Font).X) * .5f + 8.f);
        Box(-Half, -23, Half * 2, 25, Ink.CopyWithNewOpacity(.84f));
        if (Beast->Health() && Beast->HealthLimit() > 0)
            Box(-Half, -1, 2 * Half * Beast->Health() / Beast->HealthLimit(), 3, Color);
        FSlateDrawElement::MakeText(Out, Layer+1, Geo.ToPaintGeometry(FVector2f(Half*2,20),
            FSlateLayoutTransform(Center + FVector2f(7 - Half,-22))), Info,
            Font, ESlateDrawEffect::None, Color);
    }
}

void SGHPlanetView::DrawTarget(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::UIStyle;
    using GH::Planet::ETool;
    // 组合的颜色和分区提示由组合预览负责，不套用单件的红叉。
    if (!BrushHit && !EntryDrag().Pulling()) return;
    // 准星直接使用反投影时的鼠标坐标，不从切面轮廓的屏幕包围盒推算中心。
    const FVector2f Center(LocalPointer(BrushHit ? BrushHit->Pointer : AimPoint()));
    const bool bValid = BrushHit ? bCanBrush : Construction.Shown().IsSet();
    const bool bFill = EntryDrag().Pulling() || (BrushHit && BrushHit->Brush.Tool == ETool::Fill);
    const FLinearColor Color = !bValid ? Alert : bFill ? Cyan : Gold;
    const auto Stroke = [&](FVector2f A, FVector2f B, FLinearColor Tint, float Width)
    {
        const TArray<FVector2f> Points{Center + A,Center + B};
        FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,Ink,true,Width+2.8f);
        FSlateDrawElement::MakeLines(Out,Layer+1,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,Tint,true,Width);
    };
    const bool bDrawReticle = IsMouseLook() || Camera.Controls.IsOrbiting() || EntryDrag().Pulling();
    if (bDrawReticle && bValid)
    {
        const float Gap = 7.f + 5.f * float(FMath::Clamp((ClickUntil - FPlatformTime::Seconds())/.18,0.,1.));
        for (FVector2f Axis : {FVector2f(1,0),FVector2f(-1,0),FVector2f(0,1),FVector2f(0,-1)})
            Stroke(Axis * Gap, Axis * (Gap + 6.f),Color,2.3f);
        Stroke(FVector2f(-2.5,0),FVector2f(2.5,0),FLinearColor::White,5);
    }
    else if (bDrawReticle)
    {
        Stroke(FVector2f(-5,5),FVector2f(5,-5),Alert,2.5f);
        Stroke(FVector2f(-5,-5),FVector2f(5,5),Alert,2.5f);
    }

    const FVector2f Size(Geo.GetLocalSize());
    float Offset = 14.f;
    FString Text, Detail;
    if (EntryDrag().Pulling())
    {
        Text = GH::Pack::Label(EntryDrag().Item).ToString();
        Text += bValid ? GH::Building::BuildText::Label(TEXT("  松开放置"),TEXT("  Release")).ToString() :
            GH::Building::BuildText::Label(TEXT("  无法放置"),TEXT("  Blocked")).ToString();
    }
    else if (BrushHit->TreeId != INDEX_NONE)
    {
        Text = BrushHint.ToString();
        const double Range = FVector::Dist(Walker->GetActorLocation(),BrushHit->ImpactPoint);
        Detail = FString::Printf(TEXT("距离 %.1f m"), Range / 100.);
        Offset = 42.f;
    }
    else
    {
        using namespace GH::Inventory;
        const auto& Brush = BrushHit->Brush;
        const double Range = FVector::Dist(Walker->GetActorLocation(),BrushHit->ImpactPoint);
        if (!bValid) Text = Range > Brush.RangeCm ?
            FString::Printf(TEXT("超出 %.1f 米"), Brush.RangeCm / 100.) : FString(TEXT("无法施工"));
        else if (!BrushHit->bTerrain) Text = BrushHint.ToString();
        else Text = bFill ? TEXT("填充") : Brush.Tool == ETool::Tunnel ? TEXT("开凿") : TEXT("挖掘");
        if (BrushHit->Material < ResourceCount)
        {
            Text += TEXT("  ·  ");
            Text += GH::Inventory::MaterialName(BrushHit->Material);
        }
        // 斜坡上的轮廓通常横向展开，给落点和地形边界留出观察空间。
        const double Depth = Projection.Depth(BrushHit->ImpactPoint);
        const double Radius = BrushHit->TargetPiece > 0 ? Brush.CuttingRadiusCm() : Brush.RadiusCm();
        const float Pixels = float(Projection.PixelsPerDepth(Size.X) * Radius / FMath::Max(1.,Depth));
        if (bValid && !BrushHit->bTerrain && Preferences->On(GH::Options::EId::Highlight))
        {
            FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),GH::UI::RingPoints(Center, Pixels, 48),ESlateDrawEffect::None,
                Color.CopyWithNewOpacity(.8f),true,1.5f);
        }
        Offset = FMath::Clamp(Pixels,42.f,125.f);
        Detail = FString::Printf(TEXT("半径 %.1f m   距离 %.1f m"),Radius/100.,Range/100.);
    }
    const float Width = EntryDrag().Pulling() ? 126.f : 174.f;
    const float Height = EntryDrag().Pulling() ? 25.f : 46.f;
    const FVector2f Label(Center.X + Width + 24 < Size.X ? Center.X + 19 : Center.X - Width - 19,
        Center.Y + Height + Offset + 54 < Size.Y ? Center.Y + Offset : Center.Y - Height - Offset);
    FSlateDrawElement::MakeBox(Out,Layer+2,Geo.ToPaintGeometry(FVector2f(Width,Height),FSlateLayoutTransform(Label)),
        FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,Ink.CopyWithNewOpacity(.79f));
    FSlateDrawElement::MakeText(Out,Layer+3,Geo.ToPaintGeometry(FVector2f(Width,22),FSlateLayoutTransform(Label+FVector2f(9,3))),
        Text,FCoreStyle::GetDefaultFontStyle("Bold",11),ESlateDrawEffect::None,Color);
    if (!Detail.IsEmpty())
        FSlateDrawElement::MakeText(Out,Layer+3,Geo.ToPaintGeometry(FVector2f(Width,20),FSlateLayoutTransform(Label+FVector2f(9,24))),
            Detail,FCoreStyle::GetDefaultFontStyle("Regular",10),ESlateDrawEffect::None,Light);
}
