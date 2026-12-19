#include "Planet/SGHPlanetView.h"
#include "Galaxy/GHChartStyle.h"
#include "Planet/GHPlanetCharacter.h"
#include "Camera/CameraActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/DrawElements.h"

void SGHPlanetView::ClearBrush()
{
    BrushHit.Reset();
    bCanBrush = false;
    UpdateBrushMaterial();
}

void SGHPlanetView::UpdateBrushMaterial()
{
    using namespace GH::Planet;
    if (!GroundMaterial.IsValid()) return;
    auto* Material = GroundMaterial.Get();
    if (!BrushHit || !BrushHit->bTerrain)
    {
        Material->SetScalarParameterValue(TEXT("BrushRadius"),0.f);
        return;
    }

    // 同一材质实例覆盖所有地形块。按世界坐标逐像素判断，不会越过山脊或遮挡物。
    const auto& Target = *BrushHit;
    const FVector P = Target.ImpactPoint;
    const FVector Q = Target.Brush.Tool == ETool::Tunnel ? P + Target.Aim * (100. * FHomeTerrain::TunnelLength) : P;
    Material->SetVectorParameterValue(TEXT("StartCm"), FLinearColor(P.X,P.Y,P.Z));
    Material->SetVectorParameterValue(TEXT("EndCm"), FLinearColor(Q.X,Q.Y,Q.Z));
    Material->SetVectorParameterValue(TEXT("BrushTint"),
        !bCanBrush ? GH::ChartStyle::Alert : Target.Brush.Tool == ETool::Fill ? GH::ChartStyle::Cyan : GH::ChartStyle::Gold);
    Material->SetScalarParameterValue(TEXT("BrushRadius"), float(Target.Brush.RadiusCm()));
}

void SGHPlanetView::SubmitBrush()
{
    if (!Walker.IsValid() || !BrushHit || !bCanBrush || Walker->GetTraversal() != EGHTraversal::None) return;
    const auto Mode = GH::Planet::TerrainTool(Walker->HeldItem());
    const auto& Target = *BrushHit;
    if (!Mode || *Mode != Target.Brush.Tool) return;
    // 松开时只提交预览那一条射线，服务端若发现原表面已经移动则拒绝。
    LastClick = Target.ImpactPoint;
    ClickUntil = FPlatformTime::Seconds() + .18;
    Walker->Hands().StartUse(Target.ImpactPoint);
    Walker->ServerEditTerrain(uint8(Target.Brush.Tool),Target.Eye,Target.Aim,Target.ImpactPoint,
        Target.InventoryRevision,Target.Brush.HalfMeters);
}

int32 SGHPlanetView::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
    if (!bBagOpen) DrawInstruments(Geo, Out, Layer);
    if (MeleeId && IsMouseLook() && !bBuilding && Walker.IsValid()) DrawMelee(Geo, Out, Layer + 3);
    if (bWalking && (!bBagOpen || bPulling)) DrawTarget(Geo, Out, Layer + 3);
    return SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer + 10, Style, Enabled);
}

void SGHPlanetView::DrawMelee(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::ChartStyle;
    using namespace GH::Melee;
    const auto& Moves = Walker->Actions();
    if (Moves.Current() != EGHMotion::Charge) return;
    const int64 Age = Moves.HeldMs();
    const bool bWarning = Age >= TimeoutMs - 500;
    const bool bFull = Age >= FullMs;
    const bool bFlash = bFull && Age < FullMs + 130;
    const FVector2f Center(Geo.GetLocalSize() * .5f);
    const float Radius = bWarning ? 18.f + .02f * (TimeoutMs - Age) : 28.f;
    const FLinearColor Tint = bWarning ? Alert : bFlash ? FLinearColor::White : Age >= HeavyMs ? Gold : Cyan;
    const auto Point = [Center](float T, float R)
    {
        return Center + R * FVector2f(FMath::Sin(2.f * PI * T), -FMath::Cos(2.f * PI * T));
    };
    const auto Ring = [&](float Fraction, FLinearColor Color, float Width, int32 Z)
    {
        TArray<FVector2f> Points;
        Points.Reserve(49);
        for (int32 I = 0; I <= 48; ++I) Points.Add(Point(Fraction * I / 48.f, Radius));
        FSlateDrawElement::MakeLines(Out, Z, Geo.ToPaintGeometry(), MoveTemp(Points),
            ESlateDrawEffect::None, Color, true, Width);
    };
    Ring(1.f, Ink, 7.f, Layer);
    Ring(FMath::Min(1.f, float(Age) / FullMs), Tint, bFlash ? 6.f : 3.f, Layer + 1);
    constexpr float Mark = float(HeavyMs) / FullMs;
    const TArray<FVector2f> TickMark{Point(Mark, Radius-5), Point(Mark, Radius+5)};
    FSlateDrawElement::MakeLines(Out, Layer+2, Geo.ToPaintGeometry(), TickMark,
        ESlateDrawEffect::None, Light, true, 2.f);
    const FString Label = bWarning ? FString::Printf(TEXT("%.1f 秒"), FMath::CeilToInt((TimeoutMs-Age)/100.)*.1) :
        bFull ? TEXT("满蓄力") : Age >= HeavyMs ? TEXT("重击") : TEXT("轻蓄力");
    FSlateDrawElement::MakeText(Out, Layer+2, Geo.ToPaintGeometry(FVector2f(70,22),
        FSlateLayoutTransform(Center + FVector2f(-21,36))), Label,
        FCoreStyle::GetDefaultFontStyle("Bold",11), ESlateDrawEffect::None, Tint);
}

void SGHPlanetView::DrawTarget(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::ChartStyle;
    using GH::Planet::ETool;
    if (!Walker.IsValid() || (!BrushHit && !bPulling)) return;
    // 准星直接使用反投影时的鼠标坐标，不从切面轮廓的屏幕包围盒推算中心。
    const FVector2f Center(Geo.AbsoluteToLocal(BrushHit ? BrushHit->Pointer : AimPoint()));
    const bool bValid = BrushHit ? bCanBrush : BuildPreview.IsSet();
    const bool bFill = bPulling || (BrushHit && BrushHit->Brush.Tool == ETool::Fill);
    const FLinearColor Color = !bValid ? Alert : bFill ? Cyan : Gold;
    const auto Stroke = [&](FVector2f A, FVector2f B, FLinearColor Tint, float Width)
    {
        const TArray<FVector2f> Points{Center + A,Center + B};
        FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,Ink,true,Width+2.8f);
        FSlateDrawElement::MakeLines(Out,Layer+1,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,Tint,true,Width);
    };
    if (bValid)
    {
        const float Gap = 7.f + 5.f * float(FMath::Clamp((ClickUntil - FPlatformTime::Seconds())/.18,0.,1.));
        for (FVector2f Axis : {FVector2f(1,0),FVector2f(-1,0),FVector2f(0,1),FVector2f(0,-1)})
            Stroke(Axis * Gap, Axis * (Gap + 6.f),Color,2.3f);
        Stroke(FVector2f(-2.5,0),FVector2f(2.5,0),FLinearColor::White,5);
    }
    else
    {
        Stroke(FVector2f(-5,5),FVector2f(5,-5),Alert,2.5f);
        Stroke(FVector2f(-5,-5),FVector2f(5,5),Alert,2.5f);
    }

    const FVector2f Size(Geo.GetLocalSize());
    float Offset = 14.f;
    FString Text, Detail;
    if (bPulling)
    {
        Text = GH::Pack::Label(*PressedEntry).ToString();
        Text += bValid ? TEXT("  松开放置") : TEXT("  无法放置");
    }
    else
    {
        using namespace GH::Inventory;
        const auto& Brush = BrushHit->Brush;
        const double Range = FVector::Dist(Walker->GetActorLocation(),BrushHit->ImpactPoint);
        if (!bValid) Text = Range > FTerrainBrush::ReachCm ? TEXT("超出 12 米") : TEXT("无法施工");
        else Text = bFill ? TEXT("填充") : Brush.Tool == ETool::Tunnel ? TEXT("开凿") : TEXT("挖掘");
        if (BrushHit->Material < ResourceCount)
        {
            Text += TEXT("  ·  ");
            Text += Resources[BrushHit->Material].Name;
        }
        // 斜坡上的轮廓通常横向展开，给落点和地形边界留出观察空间。
        const double Depth = FVector::Dist(Camera->GetActorLocation(),BrushHit->ImpactPoint);
        Offset = FMath::Clamp(float(.5 * Size.X * Brush.RadiusCm() / FMath::Max(1.,Depth)),42.f,125.f);
        Detail = FString::Printf(TEXT("半径 %.1f m   距离 %.1f m"),Brush.RadiusM(),Range/100.);
    }
    const float Width = bPulling ? 126.f : 174.f;
    const float Height = bPulling ? 25.f : 46.f;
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
