#include "Planet/GHSurfaceInteraction.h"
#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "Planet/GHPlanetCharacter.h"

void SGHPlanetView::SyncBuildSession() const
{
    // 只浏览材料或构件时不申请施工范围。
    if (Walker.IsValid())
        Walker->Construction().SetBuildMode(Camera.Active() && Camera.OnSurface() && (Modes.Building() || (Blueprints && Blueprints->Placing())));
}

bool SGHPlanetView::HoldingStroke() const
{
    return Construction.Draft().Stroke || (BlueprintActive() && Blueprints->Held());
}

FReply SGHPlanetView::CancelConstruction()
{
    const bool bContinue = Construction.Draft().Active();
    ResetBuildView(bContinue);
    Construction.ResetIntent();
    LastBuildPoint.Reset();
    if (!bContinue)
    {
        Modes.SetTool({});
        SyncBuildSession();
    }
    return MouseLook(false);
}
