#include "UI/Surface/SGHPlanetView.h"
#include "Combat/GHMeleeContact.h"
#include "Combat/GHCombatTarget.h"
#include "Facility/GHFieldStation.h"
#include "Journey/GHCampView.h"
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

static void DrawStationLabels(const APawn& Player, const UGHPlayerSettings& Settings, const FGHCameraProjection& Projection,
    const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer)
{
    using namespace GH::UIStyle;
    const auto Font = FCoreStyle::GetDefaultFontStyle("Bold", 11);
    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const auto Draw = [&](FVector Position, const FString& Text, FLinearColor Tint)
    {
        FVector2f Point;
        if (!Projection.Project(Position, Point)) return;
        const FVector2f Size(Measure->Measure(Text, Font));
        const FVector2f Corner = Point - FVector2f(Size.X * .5f, Size.Y);
        FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(Size + FVector2f(16,8),
            FSlateLayoutTransform(Corner - FVector2f(8,4))), Frame());
        FSlateDrawElement::MakeText(Out, Layer + 1, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Corner)),
            Text, Font, ESlateDrawEffect::None, Tint);
    };
    const auto Label = [&](EGHStationSite Site, const FText& Title, FLinearColor Tint)
    {
        const auto* Station = AGHFieldStation::StationAt(*Player.GetWorld(), Site);
        if (!Station || !Station->IsAreaActive()) return;
        const FVector P = Station->GetActorLocation();
        const double Meters = FVector::Distance(P, Player.GetActorLocation()) * .01;
        if (Meters > 48.) return;
        const auto Staff = UGHHubStaff::At(*Station);
        if (!Staff.IsEmpty() && Meters <= 10.)
        {
            const auto* Nearest = GH::Camp::Nearest(Player, *Station);
            for (const auto& Person : Staff)
            {
                const bool bActive = Nearest == &Person;
                FString Name = GH::Camp::Title(Person.Service).ToString();
                if (bActive) Name = Settings.Label(EKeys::E).ToString() + TEXT("  ") + Name;
                Draw(Station->GetActorTransform().TransformPosition(Person.At(190.)), Name, bActive ? Gold : Light);
            }
            return;
        }
        Draw(P + Station->GetActorUpVector() * 205., FString::Printf(TEXT("%s   %.1f m"),
            *Settings.Hint(Title, true).ToString(), Meters), Tint);
    };
    Label(EGHStationSite::Service, INVTEXT("J   任务 · 商店 · 技能"), Gold);
    Label(EGHStationSite::Port, INVTEXT("M   星港 · 免费航班"), Cyan);
    Label(EGHStationSite::Training, INVTEXT("J   训练场"), Alert);
}

int32 SGHPlanetView::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
    if (Camera.Suspended()) return Layer;
    DrawInstruments(Geo, Out, Layer);
    if (Camera.OnSurface() && Walker.IsValid())
    {
        const auto Projection = Camera.RenderProjection(Geo);
        if (Projection && !Modes.PanelOpen())
        {
            if (!Modes.Building())
            {
                DrawStationLabels(*Walker.Get(), *Preferences, Projection, Geo, Out, Layer);
                DrawWildlife(Projection, Geo, Out, Layer + 1);
            }
            DrawImpacts(Projection, Geo, Out, Layer + 2);
        }
        if (Projection && (!Modes.BagOpen() || EntryDrag().Pulling()))
            DrawTarget(Projection, Geo, Out, Layer + 3);
    }
    const int32 Top = SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer + 10, Style, Enabled);
    if (!IsBuildAdjusting(EKeys::R)) return Top;
    DrawBuildAngle(Geo,Out,Top+1);
    return Top+2;
}

void SGHPlanetView::DrawBuildAngle(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::UIStyle;
    namespace Text = GH::Building::BuildText;
    const auto& Gesture = *BuildAdjustment;
    const FString Angle = Text::Tilt(Gesture.TiltDegrees);
    const FString Turn = Text::String(TEXT("本次旋转 "),TEXT("Rotation ")) +
        FString::Printf(TEXT("%+d°"),Gesture.TurnDegrees);
    const auto Title = FCoreStyle::GetDefaultFontStyle("Bold",19);
    const auto Detail = FCoreStyle::GetDefaultFontStyle("Bold",12);
    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const FVector2f AngleSize(Measure->Measure(Angle,Title)), TurnSize(Measure->Measure(Turn,Detail));
    const FVector2f Size(FMath::Max(AngleSize.X,TurnSize.X)+26.f,AngleSize.Y+TurnSize.Y+18.f);
    const FVector2f Point = LocalPointer(Gesture.Point);
    const FVector2f View(Geo.GetLocalSize());
    // 靠近视口边缘时换侧，不盖住光标和吸附点。
    FVector2f Corner(Point.X+Size.X+32.f <= View.X ? Point.X+24.f : Point.X-Size.X-24.f,
        Point.Y >= Size.Y+26.f ? Point.Y-Size.Y-18.f : Point.Y+24.f);
    Corner.X = FMath::Clamp(Corner.X,0.f,FMath::Max(0.f,View.X-Size.X));
    Corner.Y = FMath::Clamp(Corner.Y,0.f,FMath::Max(0.f,View.Y-Size.Y));
    FSlateDrawElement::MakeBox(Out,Layer,Geo.ToPaintGeometry(Size,FSlateLayoutTransform(Corner)),Frame());
    FSlateDrawElement::MakeText(Out,Layer+1,Geo.ToPaintGeometry(AngleSize,FSlateLayoutTransform(Corner+FVector2f(13,7))),
        Angle,Title,ESlateDrawEffect::None,Gold);
    FSlateDrawElement::MakeText(Out,Layer+1,Geo.ToPaintGeometry(TurnSize,FSlateLayoutTransform(Corner+FVector2f(13,AngleSize.Y+10))),
        Turn,Detail,ESlateDrawEffect::None,Cyan);
}

void SGHPlanetView::DrawWildlife(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_DrawWildlife);
    using namespace GH::UIStyle;
    const bool bRanged = GH::Planet::IsRanged(Walker->HeldItem());
    auto* Locked = Combat.LockedTarget.Get();
    const AGHWildBeast* Selected;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_WildlifeSelection);
        auto* Aim = Locked ? Locked : bRanged ? Combat.RangedTarget.Get() : GH::Melee::SelectTarget(*Walker.Get());
        Selected = Cast<AGHWildBeast>(Aim);
    }
    constexpr double LabelHeightCm = 135.;
    // 只标记 Q 锁定的目标。野怪的双箭头紧贴血条下沿，训练兽没有血条，直接指向头顶。
    if (const auto* Target = GH::Combat::Eligible(Locked,*Walker.Get()); Target && Target->Encounter() == Combat.LockedEncounter)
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
        if (Beast != Selected && FVector::DistSquared(P, Walker->GetActorLocation()) > FMath::Square(GH::Planet::FCombat::FocusRangeCm)) continue;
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

// 在入钻面上画两个半圆和两条公切线。起终点相同自然合成圆，斜视时由相机投影。
static TArray<FVector2f> DrillOutline(const FGHCameraProjection& Projection, const GH::Planet::FDrillStroke& Cut)
{
    const auto World = Cut.TransformBy(Cut.Frame());
    FVector Along = World.End-World.Start, Side;
    if (Along.Normalize()) Side = World.Inward.Cross(Along);
    else World.Inward.FindBestAxisVectors(Along,Side);

    constexpr int32 Steps = 24;
    TArray<FVector2f> Points;
    Points.SetNumUninitialized(2*(Steps+1)+1);
    for (int32 I = 0; I <= Steps; ++I)
    {
        double Sin, Cos;
        FMath::SinCos(&Sin,&Cos,UE_DOUBLE_PI*I/Steps);
        const FVector Offset = (Side*Cos+Along*Sin)*Cut.Radius;
        if (!Projection.Project(World.End+Offset,Points[I]) ||
            !Projection.Project(World.Start-Offset,Points[I+Steps+1])) return {};
    }
    Points.Last() = Points[0];
    return Points;
}

void SGHPlanetView::DrawTarget(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::UIStyle;
    using GH::Planet::ETool;
    // 组合的颜色和分区提示由组合预览负责，不套用单件的红叉。
    const auto& BrushHit = BrushInput.Target();
    if (!BrushHit && !EntryDrag().Pulling()) return;
    // 准星直接使用反投影时的鼠标坐标，不从切面轮廓的屏幕包围盒推算中心。
    const FVector2f Center(LocalPointer(BrushHit ? BrushHit->Pointer : AimPoint()));
    const bool bValid = BrushHit ? BrushInput.Ready() || BrushHit->bIdleCut : Construction.Shown().IsSet();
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
        const float Gap = 7.f + 5.f * float(FMath::Clamp((BrushInput.ClickUntil - FPlatformTime::Seconds())/.18,0.,1.));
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
        if (BrushHit->TargetPiece > 0) Text = BrushHint.ToString();
        else if (!bValid) Text = Range > Brush.RangeCm ?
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
            const auto Points = BrushHit->TargetPiece > 0 ? DrillOutline(Projection,BrushHit->Cut) :
                GH::UI::RingPoints(Center,Pixels,48);
            if (!Points.IsEmpty())
                FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,
                    Color.CopyWithNewOpacity(.8f),true,1.5f);
        }
        Offset = FMath::Clamp(Pixels,42.f,125.f);
        Detail = BrushHit->TargetPiece > 0 ? FString::Printf(TEXT("半径 %g cm   距离 %.1f m"),Radius,Range/100.) :
            FString::Printf(TEXT("半径 %.1f m   距离 %.1f m"),Radius/100.,Range/100.);
    }
    const float Width = EntryDrag().Pulling() ? 126.f : !bValid && BrushHit->TargetPiece > 0 ? 240.f : 174.f;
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
