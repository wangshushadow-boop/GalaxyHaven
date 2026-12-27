#include "Planet/SGHPlanetView.h"
#include "Combat/GHImpactRouter.h"
#include "Building/GHBuildText.h"
#include "Galaxy/GHChartStyle.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Debug/GHDebug.h"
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
    const FVector Q = Target.Brush.Tool == ETool::Tunnel ? P + Target.Aim * (100. * Target.Brush.LengthM) : P;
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
    using GH::Planet::ETool;
    if (!Mode || uint8(*Mode) != Target.Tool) return;
    if (*Mode == ETool::Dig)
    {
        if (!bDrillHeld || Target.MovingTarget.IsStale()) return;
        // 每次按下只伐一棵。树干消失后，不能把持续按住的钻机转向后方地面。
        NextDrill = Target.TreeId != INDEX_NONE ? TNumericLimits<double>::Max() : FPlatformTime::Seconds() + FMath::Max(.02,
            GH::Debug::Read(Walker->GetWorld(),EGHParam::TerrainInterval) / 1000.);
    }
    // 整笔提交按下时显示的预览。松开鼠标时不能替换成更新的现场版本。
    if (!Walker->TerrainTool().SubmitTerrain(Target)) return;
    LastClick = Target.ImpactPoint;
    ClickUntil = FPlatformTime::Seconds() + .18;
    Walker->Hands().StartUse(Target.ImpactPoint);
}

int32 SGHPlanetView::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
    DrawInstruments(Geo, Out, Layer);
    if (bWalking && bNetworkPlayer && !Modes.PanelOpen() && !Modes.Building())
    {
        DrawWildlife(Geo, Out, Layer + 1);
        if (Player.IsValid())
            if (auto* FX = Player->GetWorld()->GetSubsystem<UGHImpactRouter>())
                FX->Draw(*Player.Get(), Geo, Out, Layer + 2);
    }
    if (bWalking && (!Modes.BagOpen() || EntryDrag().Pulling())) DrawTarget(Geo, Out, Layer + 3);
    return SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer + 10, Style, Enabled);
}

void SGHPlanetView::DrawWildlife(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::ChartStyle;
    if (!Walker.IsValid() || !Player.IsValid() || !Camera.IsValid()) return;
    int32 Width, Height;
    Player->GetViewportSize(Width, Height);
    if (Width <= 0 || Height <= 0) return;
    const bool bRanged = GH::Planet::IsRanged(Walker->HeldItem());
    const auto* Locked = LockedTarget.Get();
    const auto* Selected = Locked ? Cast<AGHWildBeast>(Locked) :
        bRanged ? Cast<AGHWildBeast>(BowTarget.Get()) : AGHWildBeast::Nearest(*Walker.Get());
    constexpr double LabelHeightCm = 135.;
    // 只标记 Q 锁定的目标。野怪的双箭头紧贴血条下沿，训练兽没有血条，直接指向头顶。
    if (Locked && Locked->Health() > 0 && Locked->Encounter() == LockedEncounter)
    {
        FVector2D Pixel;
        const bool bHasLabel = Selected != nullptr;
        const FVector Point = Locked->GetActorLocation() + Locked->GetActorUpVector() * (bHasLabel ? LabelHeightCm : 90.);
        if (Player->ProjectWorldLocationToScreen(Point,Pixel))
        {
            FVector2f Tip(Pixel.X * Geo.GetLocalSize().X / Width, Pixel.Y * Geo.GetLocalSize().Y / Height);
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
    for (auto* Beast : TActorRange<AGHWildBeast>(Player->GetWorld()))
    {
        const FVector P = Beast->GetActorLocation();
        // 保留近处威胁的标签，远处仅显示实际出箭射线首先碰到的野兽。
        if (Beast != Selected && FVector::DistSquared(P, Walker->GetActorLocation()) > FMath::Square(1600.)) continue;
        FVector2D Pixel;
        if (!Player->ProjectWorldLocationToScreen(P + Beast->GetActorUpVector() * LabelHeightCm, Pixel) ||
            Player->GetWorld()->LineTraceTestByChannel(Camera->GetActorLocation(), P, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(WildLabel), true, Walker.Get()))) continue;
        const FVector2f Center(Pixel.X * Geo.GetLocalSize().X / Width, Pixel.Y * Geo.GetLocalSize().Y / Height);
        const bool bThreat = Beast->Target() == Walker.Get();
        const bool bWarn = Beast->Phase() == EGHWildPhase::Windup;
        const FLinearColor Color = bWarn ? Alert : Beast == Selected ? Cyan : Gold;
        const auto Box = [&](float X, float Y, float W, float H, FLinearColor Tint)
        {
            FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(W,H),
                FSlateLayoutTransform(Center + FVector2f(X,Y))), FCoreStyle::Get().GetBrush("WhiteBrush"),
                ESlateDrawEffect::None, Tint);
        };
        const TCHAR* Label = !Beast->Health() ? TEXT("已击杀") :
            bWarn ? (bThreat ? TEXT("即将扑咬！Ctrl 翻滚") : TEXT("准备扑咬")) :
            Beast->Phase() == EGHWildPhase::Return ? TEXT("返回领地") :
            Beast == Locked ? TEXT("已锁定") :
            Beast == Selected && bRanged ? TEXT("射击目标") :
            Beast == Selected ? (GH::Planet::CanMelee(Walker->HeldItem()) ? TEXT("左键攻击") : TEXT("X 收起工具")) :
            bThreat ? TEXT("追击中") : TEXT("");
        const auto* Species = Beast->Definition();
        const FString Info = FString::Printf(TEXT("%s %s   %d/%d"), Species ? *Species->Label : TEXT("野怪"),
            Label, Beast->Health(), Beast->HealthLimit());
        const float Half = FMath::Max(60.f, Info.Len() * 6.f + 8.f);
        Box(-Half, -23, Half * 2, 25, Ink.CopyWithNewOpacity(.84f));
        if (Beast->Health() && Beast->HealthLimit() > 0)
            Box(-Half, -1, 2 * Half * Beast->Health() / Beast->HealthLimit(), 3, Color);
        FSlateDrawElement::MakeText(Out, Layer+1, Geo.ToPaintGeometry(FVector2f(Half*2,20),
            FSlateLayoutTransform(Center + FVector2f(7 - Half,-22))), Info,
            FCoreStyle::GetDefaultFontStyle("Bold",10), ESlateDrawEffect::None, Color);
    }
}

void SGHPlanetView::DrawTarget(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using namespace GH::ChartStyle;
    using GH::Planet::ETool;
    // 组合的颜色和分区提示由组合预览负责，不套用单件的红叉。
    if (!Walker.IsValid() || (!BrushHit && !EntryDrag().Pulling())) return;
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
    const bool bDrawReticle = IsMouseLook() || PointerState.IsOrbiting() || EntryDrag().Pulling();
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
        const double Depth = FVector::Dist(Camera->GetActorLocation(),BrushHit->ImpactPoint);
        const double Radius = BrushHit->TargetPiece > 0 ? Brush.CuttingRadiusCm() : Brush.RadiusCm();
        const double Fov = FMath::DegreesToRadians(Camera->GetCameraComponent()->FieldOfView);
        const float Pixels = float(.5 * Size.X * Radius / FMath::Max(1.,Depth * FMath::Tan(.5 * Fov)));
        if (bValid && !BrushHit->bTerrain && Preferences->On(GH::Options::EId::Highlight))
        {
            TArray<FVector2f> Ring;
            for (int32 I = 0; I <= 48; ++I)
            {
                const float Angle = I * UE_TWO_PI / 48.f;
                Ring.Add(Center + FVector2f(FMath::Cos(Angle),FMath::Sin(Angle)) * Pixels);
            }
            FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),Ring,ESlateDrawEffect::None,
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
