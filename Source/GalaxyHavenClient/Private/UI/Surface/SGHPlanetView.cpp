#include "UI/Surface/SGHPlanetView.h"
#include "Camera/CameraActor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHGroundItem.h"
#include "Inventory/GHInventoryComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHDistantPlanet.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Settings/SGHSettingsMenu.h"
#include "Widgets/SWindow.h"

void SGHPlanetView::Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home,
    const TSharedRef<GH::Pack::FPackMemory>& Memory, const TSharedRef<GH::Pack::FHotbar>& Bindings)
{
    Player = Controller;
    Preferences = Controller->GetLocalPlayer()->GetSubsystem<UGHPlayerSettings>();
    // 切出游戏窗口时 Slate 可能保留控件焦点，切回后不能沿用未收到松键的输入。
    if (const auto* Viewport = Controller->GetWorld()->GetGameViewport())
        if (auto Window = Viewport->GetWindow())
            Window->GetOnWindowDeactivatedEvent().AddSP(this, &SGHPlanetView::InterruptInput, GH::Planet::EInputLoss::Focus);
    OpenScene(*Controller);
    Camera.RequestLanding(Args._AutoLand);
    ReturnToChart = Args._OnReturn;
    BuildSurfaceLayout(Home, Memory, Bindings);
}

bool SGHPlanetView::WaitingForOrbit() const
{
    // 只有首次打开全景需要整球外壳。自动降落由本地现场与受控角色决定。
    return !Camera.PendingLanding() && !Camera.Actor() && DistantPlanet.IsValid() && !DistantPlanet->IsReady();
}

void SGHPlanetView::Tick(const FGeometry& Geometry, double, float DeltaSeconds)
{
    if (DeltaSeconds > 0.f)
        SmoothedFPS = FMath::FInterpTo(SmoothedFPS,1.f / DeltaSeconds,DeltaSeconds,4.f);
    if (DistantPlanet.IsValid())
    {
        DistantPlanet->SetOrbitEye(Camera.OrbitEye());
        if (WaitingForOrbit()) return;
    }
    UpdateSceneCamera(Geometry);
    if (bNetworkPlayer && Camera.Actor()) Buildings.UpdateWinches(*Camera.Actor(), TerrainMaterial.Get());
    if (!Camera.Active()) return;
    if (EntryDrag().Pressed())
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || !Pack->DragValid() || !Walker.IsValid()) AbortEntryDrag();
    }
    if (Hotbar && Camera.OnSurface())
        Hotbar->Refresh(ActiveEntry(), Modes.Placing() ? Construction.Part() : FGHPartSpec{});
    UpdateCombatInput();
    if (Walker.IsValid())
    {
        SyncBuildSession();
        Suit.UpdateShadow(*Walker.Get());
        Walker->Hands().PreviewCarry(Camera.OnSurface() && !Modes.CampOpen() && !EntryDrag().Pulling() &&
            (Modes.Placing() || (Blueprints && Blueprints->Quick())));
        if (Camera.OnSurface()) UpdateWalking(DeltaSeconds);
    }
}

void SGHPlanetView::UpdateWalking(float DeltaSeconds)
{
    // 拖动和旋转共用按下时的视点，避免相机跟随或缩放让拼接点漂移。
    if (bDrillHeld && (!HasMouseCapture() || !HasKeyboardFocus() || Modes.Building() ||
        Walker->HeldItem() != EGHHeldItem::Drill || Walker->GetTraversal() != EGHTraversal::None))
        bDrillHeld = false;
    const bool bHoldingBrush = Camera.Controls.IsPressed() && !bDrillHeld && !Modes.Building() && !Camera.Controls.IsDragging() && BrushHit.IsSet();
    if (BuildRotation && !RotationTarget()) BuildRotation.Reset();
    bool bHoldView = BuildRotation || HoldingStroke() || bHoldingBrush;
    if (UsingBuildView() && Camera.Actor() && (bHoldView || BuildFocus.Pinned() || Construction.Draft().Anchor || Construction.Draft().Frozen))
    {
        // F10 缩小范围或专服校正球心后，不再沿越界的旧视点提交。
        const auto Area = Walker->Construction().GetBuildArea();
        if (BuildFocus.Pinned() && !Area.Contains(BuildFocus.Target()->Eye))
            UnlockPlacement();
        Construction.CheckArea(Area);
        if (bHoldView && !Camera.InBuildArea(Area))
        {
            Camera.Controls.CancelClick();
            Construction.CancelStroke();
            BuildRotation.Reset();
            if (Blueprints) Blueprints->CancelPress();
            bHoldView = false;
        }
    }
    if (bHoldView) Camera.StopFeedback();
    else UpdateFollowCamera(DeltaSeconds);
    UpdateAimFeedback(DeltaSeconds);
    Placements.Update(*Walker.Get(), Player.Get());
    BlockGun.Update(Walker->Construction().GetBuildReply(), DeltaSeconds);

    if (Menu->Active()) return;
    // 只复用帧刷新。按下、松开、确认等输入事件始终重新求解。
    TGuardValue<bool> PassivePreview(bPassivePreview,true);
    if (Blueprints) Blueprints->Update(Walker);
    if (Modes.CampOpen() || (BlueprintControlsInput() && !Blueprints->Aiming())) return;
    if (!Modes.BagOpen() && FPlatformTime::Seconds() >= NextPickupScan)
    {
        NextPickupScan = FPlatformTime::Seconds() + .2;
        if (auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>()) NearbyItem = Bag->NearestItem();
    }
    // 背包只接管指针。移动与相机继续更新，场景操作仅允许主动拖出的物品预览。
    const bool bTraversing = Walker->GetTraversal() != EGHTraversal::None;
    if (Modes.BagOpen())
    {
        if (EntryDrag().Pulling()) AimEntry(LastPoint);
    }
    else if (!bTraversing && !BlueprintControlsInput() && Walker->Actions().Allows(EGHMotion::Tool))
    {
        if (!bHoldingBrush && (HasKeyboardFocus() || !HasTerrainTool())) AimBrush(AimPoint());
        if (bDrillHeld && FPlatformTime::Seconds() >= NextDrill) SubmitBrush();
    }
    else
    {
        if (bTraversing) SetAim(false);
        Construction.CancelStroke();
        ClearBuildPreview();
        ClearBrush();
    }
    if (!bTraversing && !IsBuildFlying() && !Camera.Detached()) ApplyWalkInput();
}

SGHPlanetView::~SGHPlanetView()
{
    FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
    CloseScene();
}
