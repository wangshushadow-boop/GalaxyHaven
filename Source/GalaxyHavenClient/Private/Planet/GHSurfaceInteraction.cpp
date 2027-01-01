#include "Planet/GHSurfaceInteraction.h"
#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "Planet/GHPlanetCharacter.h"

void SGHPlanetView::ChangeTool(TOptional<EGHBuildAction> Action, TOptional<FGHPartSpec> Part)
{
    // 旧按压只能松开，不得确认新工具。已经提交的请求继续由 Placements 跟踪。
    PointerInput.CancelClick();
    BrushInput.Release();
    ResetBuildView();
    BlockGun = {};
    const bool bKeepLength = (Part || BlueprintActive()) && (!Modes.Building() || Modes.Placing());
    Construction.Select(Part, bKeepLength);
    Modes.SetTool(Action);
    ClearBrush();
    ClearBuildPreview();
    SyncBuildSession();
}

void SGHPlanetView::SyncBuildSession() const
{
    // 只浏览材料或构件时不申请施工范围。
    if (!Walker.IsValid() || !Walker->Construction()) return;
    const bool bActive = Camera.Active() && Camera.OnSurface() && (Modes.Building() || (Blueprints && Blueprints->Placing()));
    Walker->Construction()->SetBuildMode(bActive);
    if (bActive && Walker->HeldItem() != EGHHeldItem::Empty)
        Walker->Hands().EquipEntry(GH::Pack::EEntry::Empty);
}

bool SGHPlanetView::HoldingStroke() const
{
    return Construction.Draft().Stroke || (BlueprintActive() && Blueprints->Held());
}

FReply SGHPlanetView::CancelConstruction()
{
    if (Construction.CancelDraft()) ResetBuildView();
    else ChangeTool({});
    return MouseLook(false);
}
