#include "UI/Surface/SGHPlanetView.h"
#include "Engine/GameViewportClient.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHDistantPlanet.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Settings/SGHSettingsMenu.h"
#include "Widgets/SWindow.h"

bool SGHPlanetView::CanInteract() const
{
    return CanSwitchPanel() && !Modes.PanelOpen() && !BlueprintControlsInput() && !EntryDrag().Pressed() &&
        Walker.IsValid() && Player.IsValid() && Player->GetPawn() == Walker.Get() && WalkerEpoch.Matches(*Walker.Get());
}

void SGHPlanetView::UpdateInteractionHints()
{
    // 面板或其他视角接管后丢弃提示，恢复操作时立即重查。按键只查询对应目标。
    if (!CanInteract()) InteractionHints = {};
    else if (const double Now = FPlatformTime::Seconds(); Now >= InteractionHints.NextScan)
    {
        FInteractionHints Hints;
        Hints.NextScan = Now + .2;
        if (const auto* Bag = UGHInventoryComponent::ForPlayer(*Walker.Get()))
        {
            Hints.Pickup = Bag->PickupOption();
            Hints.Chest = Bag->ChestOption();
        }
        const auto* Person = Walker.IsValid() ? UGHHubStaff::TalkTarget(*Walker.Get()) : nullptr;
        if (Person) Hints.AttendantId = Person->Id;
        InteractionHints = Hints;
    }
}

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
    ReturnToChart = Args._OnReturn;
    BuildSurfaceLayout(Home, Memory, Bindings);
}

bool SGHPlanetView::WaitingForOrbit() const
{
    // 全景模式重建镜头时等待整球外壳。跟随角色只需要本地现场与专服分配的角色。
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
    Buildings.UpdateWinches();
    if (!Camera.Active()) return;
    if (EntryDrag().Pressed())
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || !Pack->CanContinueDrag() || !Walker.IsValid()) AbortEntryDrag();
    }
    if (Hotbar && Camera.OnSurface())
        Hotbar->Refresh(ActiveEntry(), Modes.Placing() ? Construction.Part() : FGHPartSpec{});
    UpdateCombatInput();
    if (Walker.IsValid())
    {
        Suit.UpdateShadow(*Walker.Get());
        Walker->Hands().PreviewCarry(Camera.OnSurface() && !Modes.CampOpen() && !EntryDrag().Pulling() &&
            (Modes.Placing() || (Blueprints && Blueprints->Quick())));
        if (Camera.OnSurface()) UpdateWalking(DeltaSeconds);
    }
    UpdateInteractionHints();
}

void SGHPlanetView::UpdateWalking(float DeltaSeconds)
{
    // 建造手势只保存落点。相机照常跟随，地形笔刷仍按原规则固定视点。
    if (BrushInput.Held() && (!HasMouseCapture() || !HasKeyboardFocus() || Modes.Building() ||
        Walker->HeldItem() != EGHHeldItem::Drill || Walker->GetTraversal() != EGHTraversal::None))
        BrushInput.Release();
    const bool bHoldingBrush = PointerInput.IsPressed() && !BrushInput.Held() && !UsingBuildView() && !PointerInput.IsDragging() && BrushInput.Target().IsSet();
    if (BuildAdjustment && !Camera.Controls.IsOrbiting() && !AlignmentTarget()) EndBuildAdjustment();
    const auto* Builder = Walker->Construction();
    if (UsingBuildView() && (BuildFocus.Pinned() || Construction.Draft().Anchor || Construction.Draft().Frozen))
    {
        const auto Area = Builder->GetBuildArea();
        if (BuildFocus.Pinned() && !Area.Contains(BuildFocus.Target()->Point)) UnlockPlacement();
        Construction.CheckArea(Area);
    }
    if (bHoldingBrush) Camera.StopFeedback();
    else UpdateFollowCamera(DeltaSeconds);
    UpdateAimFeedback(DeltaSeconds);
    Placements.Update(*Walker.Get(), Player.Get());
    if (Builder) BlockGun.Update(Builder->GetBuildReply(), DeltaSeconds);

    if (Menu->Active()) return;
    if (Blueprints) Blueprints->Update(Walker);
    if (Walk.bRollHeld) TryRoll(false);
    if (Modes.CampOpen() || (BlueprintControlsInput() && !Blueprints->Aiming())) return;
    // 背包只接管指针。移动与相机继续更新，场景操作仅允许主动拖出的物品预览。
    const auto Travel = Walker->GetTraversal();
    const bool bTraversing = Travel != EGHTraversal::None;
    if (Modes.BagOpen())
    {
        if (EntryDrag().Pulling()) AimEntry(LastPoint);
    }
    else if (!bTraversing && !BlueprintControlsInput() && Walker->Actions().Allows(EGHMotion::Tool))
    {
        // 只有悬停刷新可复用上一帧预览，输入事件始终重新求解。
        if (!bHoldingBrush && (HasKeyboardFocus() || !HasTerrainTool())) AimBrush(AimPoint(), nullptr, true);
        if (BrushInput.Due()) SubmitBrush();
    }
    else
    {
        if (bTraversing) SetAim(false);
        Construction.CancelStroke();
        ClearBuildPreview();
        ClearBrush();
    }
    if (!bTraversing || Travel == EGHTraversal::Climb)
    {
        // 走位只改变观察视角。鼠标重新选点后，下一帧继续沿用新落点。
        if (UsingBuildView() && !HoldingStroke() && !Walker->GetVelocity().IsNearlyZero()) BuildFocus.PinTarget();
        ApplyWalkInput();
    }
}

SGHPlanetView::~SGHPlanetView()
{
    FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
    CloseScene();
}
