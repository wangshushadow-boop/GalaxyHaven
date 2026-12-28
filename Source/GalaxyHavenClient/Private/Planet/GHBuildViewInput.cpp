#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/SGHBlueprintPanel.h"

bool SGHPlanetView::UsingBuildView() const
{
    return Camera.OnSurface() && Walker.IsValid() && !Modes.PanelOpen() &&
        (Modes.Building() || (BlueprintActive() && Blueprints->Aiming()));
}

bool SGHPlanetView::PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bDrag) const
{
    // 固定的落点只影响起点。拖建终点始终取自当前视角，按世界空间的轴或面投影。
    if (bDrag) return AimRay(Position,Eye,Aim);
    if (BuildFocus.Pinned())
    {
        Eye = BuildFocus.Target()->Eye;
        Aim = BuildFocus.Target()->Aim;
        return true;
    }
    if (!AimRay(Position,Eye,Aim)) return false;
    if (Modes.Placing() || (BlueprintActive() && Blueprints->Placing())) BuildFocus.Stabilize(Eye,Aim);
    return true;
}

void SGHPlanetView::ResetBuildView()
{
    BuildAdjustment.Reset();
    BuildFocus.Reset();
}
