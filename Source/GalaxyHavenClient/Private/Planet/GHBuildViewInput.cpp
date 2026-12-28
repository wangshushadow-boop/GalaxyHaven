#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/SGHBlueprintPanel.h"

bool SGHPlanetView::UsingBuildView() const
{
    return Camera.OnSurface() && Walker.IsValid() && !Modes.PanelOpen() &&
        (Modes.Building() || (BlueprintActive() && Blueprints->Aiming()));
}

bool SGHPlanetView::PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bDrag) const
{
    if (!BuildFocus.Pinned())
    {
        if (!AimRay(Position,Eye,Aim)) return false;
        if (!bDrag && (Modes.Placing() || (BlueprintActive() && Blueprints->Placing())))
            BuildFocus.Stabilize(Eye,Aim);
        return true;
    }
    const auto& Target = *BuildFocus.Target();
    Eye = Target.Eye;
    Aim = Target.Aim;
    if (!bDrag) return true;

    // 转镜后原接点可能已离开光标。只把本次按下后的位移投回原射线，避免误取远处背景。
    FVector CurrentEye, From, To;
    if (!AimRay(PressPoint,CurrentEye,From) || !AimRay(Position,CurrentEye,To)) return false;
    const double Depth = (Target.Point-CurrentEye).Dot(From);
    const double Cosine = From.Dot(To);
    if (Depth <= 0. || Cosine <= 1.e-6) return false;
    const FVector Delta = (To/Cosine-From)*Depth;
    Aim = (Aim*(Target.Point-Eye).Dot(Aim)+Delta).GetSafeNormal();
    return Aim.IsNormalized();
}

void SGHPlanetView::ResetBuildView()
{
    BuildRotation.Reset();
    BuildFocus.Reset();
}
