#include "Planet/SGHPlanetView.h"
#include "Settings/SGHSettingsMenu.h"
#include "Engine/LocalPlayer.h"
#include "Widgets/SOverlay.h"
#include "Combat/GHImpactRouter.h"
#include "Inventory/SGHHotbar.h"
#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildText.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHHomeBuilding.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHGroundItem.h"
#include "Inventory/GHStorageChest.h"
#include "Inventory/SGHFieldPack.h"
#include "Journey/GHJourney.h"
#include "Planet/GHFallenRock.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Camera/CameraActor.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Widgets/SWindow.h"

using Setting = GH::Options::EId;

void SGHPlanetView::Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home)
{
    Player = Controller;
    Preferences = Controller->GetLocalPlayer()->GetSubsystem<UGHPlayerSettings>();
    // 切出游戏窗口时 Slate 可能保留控件焦点，切回后不能沿用未收到松键的输入。
    if (const auto* Viewport = Controller->GetWorld()->GetGameViewport())
        if (auto Window = Viewport->GetWindow())
            Window->GetOnWindowDeactivatedEvent().AddSP(this, &SGHPlanetView::InterruptInput, GH::Planet::EInputLoss::Focus);
    ConfigureBuildTools(*Controller->GetWorld());
    bNetworkPlayer = Controller->GetNetMode() == NM_Client;
    auto* State = Controller->GetWorld()->GetGameState<AGHGalaxyGameState>();
    TerrainMaterial.Reset(LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly")));
    auto* Ground = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/GalaxyHaven/Terrain/M_GHBrushGround.M_GHBrushGround"));
    if (Ground) GroundMaterial.Reset(UMaterialInstanceDynamic::Create(Ground,GetTransientPackage()));
    if (State && TerrainMaterial.IsValid() && GroundMaterial.IsValid())
    {
        Terrain = State->Home().Terrain();
        Scene = State->Home().Open();
    }
    if (Scene.IsValid())
    {
        if (bNetworkPlayer)
        {
            auto* World = Controller->GetWorld();
            for (auto* Character : TActorRange<AGHPlanetCharacter>(World)) DecorateActor(Character);
            for (auto* Item : TActorRange<AGHGroundItem>(World)) DecorateActor(Item);
            for (auto* Chest : TActorRange<AGHStorageChest>(World)) DecorateActor(Chest);
            SpawnHandle = World->AddOnActorSpawnedHandler(
                FOnActorSpawned::FDelegate::CreateSP(this, &SGHPlanetView::DecorateActor));
            // 地表可以先于视图就绪。重回星图后复用已有的地表与角色。
            const auto RestoreSurface = [this](UDynamicMeshComponent* Surface, FIntVector Origin)
            {
                if (!Surface) return;
                // 重回星球时保留已有顶点色，但必须换到本次视图的材质实例。
                Surface->SetMaterial(0, Surface->ComponentHasTag(TEXT("HomeSurface")) ? GroundMaterial.Get() : TerrainMaterial.Get());
                if (Surface->GetMesh()->Attributes()->HasPrimaryColors()) return;
                GH::Planet::ColorSurface(*Surface->GetMesh(), Origin, *Terrain, Surface->ComponentHasTag(TEXT("HomeSurface")));
                Surface->NotifyMeshUpdated();
            };
            TInlineComponentArray<UDynamicMeshComponent*> Surfaces(Scene.Get());
            for (auto* Surface : Surfaces)
                if (Surface->ComponentHasTag(TEXT("HomeSurface"))) RestoreSurface(Surface, FIntVector(0));
            for (auto* Actor : TActorRange<AGHFallenRock>(World))
                if (const auto* Rock = Actor->GetRock())
                    RestoreSurface(Cast<UDynamicMeshComponent>(Actor->GetRootComponent()), Rock->Origin);
            // 切回星图期间仍会收到建造结果，重新进入时为已就绪的碰撞补齐外观。
            for (const auto& Piece : State->Structures().Pieces())
                if (auto* Box = Piece.Body.Get())
                    Buildings.AddVisual(*Box, Piece, TerrainMaterial.Get());
            for (auto* Group : TActorRange<AGHBuildingDebris>(World))
                Buildings.AddDebris(*Group, TerrainMaterial.Get());
        }
        Scene->OnSurfaceBuilt.AddSPLambda(this,
            [this](UDynamicMeshComponent& Surface, UE::Geometry::FDynamicMesh3& Mesh, FIntVector Origin)
            {
                Surface.SetMaterial(0, Surface.ComponentHasTag(TEXT("HomeSurface")) ? GroundMaterial.Get() : TerrainMaterial.Get());
                GH::Planet::ColorSurface(Mesh, Origin, *Terrain, Surface.ComponentHasTag(TEXT("HomeSurface")));
            });
        Scene->OnBuildingAdded.AddSPLambda(this, [this](UGHBuildingBox& Box, const GH::Building::FPiece& Piece)
        {
            Buildings.AddVisual(Box, Piece, TerrainMaterial.Get());
        });
        Scene->OnDebrisAdded.AddSPLambda(this, [this](AGHBuildingDebris& Group)
        {
            Buildings.AddDebris(Group, TerrainMaterial.Get());
        });
    }
    SetVisibility(EVisibility::Visible);
    SetClipping(EWidgetClipping::ClipToBounds);
    SetCursor(TAttribute<TOptional<EMouseCursor::Type>>::CreateLambda([this]() -> TOptional<EMouseCursor::Type>
    {
        if (!bWalking) return EMouseCursor::GrabHand;
        if (Modes.CampOpen() || (BlueprintControlsInput() && !Blueprints->Aiming())) return EMouseCursor::Default;
        if (Modes.BagOpen()) return EntryDrag().Pulling() ? EMouseCursor::None : EMouseCursor::Default;
        if (PointerState.IsOrbiting() && Blueprints && Blueprints->Browsing()) return EMouseCursor::Default;
        return IsMouseLook() || PointerState.IsOrbiting() ? EMouseCursor::None : EMouseCursor::Default;
    }));
    bAutoLand = Args._AutoLand;
    ReturnToChart = Args._OnReturn;
    ChildSlot
    [
        SNew(SOverlay)
        + SOverlay::Slot()[BuildHUD(Home,Args._Hotbar)]
        + SOverlay::Slot()[SAssignNew(Menu,SGHSettingsMenu,Preferences).OnResume(this,&SGHPlanetView::ResumeGame)]
    ];
}

void SGHPlanetView::Tick(const FGeometry& Geometry, double, float DeltaSeconds)
{
    if (DeltaSeconds > 0.f)
        SmoothedFPS = FMath::FInterpTo(SmoothedFPS,1.f / DeltaSeconds,DeltaSeconds,4.f);
    if (BlueprintActive() && !Walker.IsValid()) Blueprints->Close();
    if (EntryDrag().Pressed())
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || !Pack->DragValid() || !Walker.IsValid()) AbortEntryDrag();
    }
    if (Hotbar && bWalking)
        Hotbar->Refresh(ActiveEntry(), Modes.Placing() ? Construction.Part() : FGHPartSpec{});
    UpdateCombatInput();
    // 联机接管角色时，延迟到达的视角切换可能把本地相机换回角色。
    if (bNetworkPlayer && Camera.IsValid() && Player.IsValid() && Player->GetViewTarget() != Camera.Get())
        Player->SetViewTarget(Camera.Get());
    if (bNetworkPlayer && Camera.IsValid())
        Buildings.UpdateWinches(*Camera.Get(), TerrainMaterial.Get());
    if (Walker.IsValid())
    {
        SyncBuildSession();
        Suit.UpdateShadow(*Walker.Get());
        Walker->Hands().PreviewCarry(bWalking && !Modes.CampOpen() && !EntryDrag().Pulling() &&
            (Modes.Placing() || (Blueprints && Blueprints->Quick())));
        if (bWalking)
        {
            UpdateWalking(DeltaSeconds);
            return;
        }
    }
    UpdateSceneCamera(Geometry);
}

void SGHPlanetView::UpdateWalking(float DeltaSeconds)
{
    // 拖动和旋转共用按下时的视点，避免相机跟随或缩放让拼接点漂移。
    if (bDrillHeld && (!HasMouseCapture() || !HasKeyboardFocus() || Modes.Building() ||
        Walker->HeldItem() != EGHHeldItem::Drill || Walker->GetTraversal() != EGHTraversal::None))
        bDrillHeld = false;
    const bool bHoldingBrush = PointerState.IsPressed() && !bDrillHeld && !Modes.Building() && !PointerState.IsDragging() && BrushHit.IsSet();
    if (BuildRotation && !RotationTarget()) BuildRotation.Reset();
    bool bHoldView = BuildRotation || HoldingStroke() || bHoldingBrush;
    if (UsingBuildView() && Camera.IsValid() && (bHoldView || BuildFocus.Pinned() || Construction.Draft().Anchor || Construction.Draft().Frozen))
    {
        // F10 缩小范围或专服校正球心后，不再沿越界的旧视点提交。
        const auto Area = Walker->Construction().GetBuildArea();
        if (BuildFocus.Pinned() && !Area.Contains(BuildFocus.Target()->Eye))
            UnlockPlacement();
        Construction.CheckArea(Area);
        if (bHoldView && !Area.Contains(Camera->GetActorLocation()))
        {
            PointerState.CancelClick();
            Construction.CancelStroke();
            BuildRotation.Reset();
            if (Blueprints) Blueprints->CancelPress();
            bHoldView = false;
        }
    }
    if (!bHoldView)
        FollowCharacter(DeltaSeconds);
    UpdateAimFeedback(DeltaSeconds);
    Placements.Update(*Walker.Get(), Player.Get());
    BlockGun.Update(Walker->Construction().GetBuildReply(), DeltaSeconds);

    if (Menu->Active()) return;
    // 只复用帧刷新。按下、松开、确认等输入事件始终重新求解。
    TGuardValue<bool> PassivePreview(bPassivePreview,true);
    if (Blueprints) Blueprints->Update(Walker,Camera);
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
    if (!bTraversing && !IsBuildFlying() && !BuildCamera.bDetached) ApplyWalkInput();
}

void SGHPlanetView::ApplyWalkInput()
{
    const auto Held = [this](FKey Key, FKey Arrow) { return HeldKeys.Contains(Key) || HeldKeys.Contains(Arrow); };
    const double Forward = (bRunLocked || Held(EKeys::W,EKeys::Up)) - Held(EKeys::S,EKeys::Down);
    const double Right = Held(EKeys::D,EKeys::Right) - Held(EKeys::A,EKeys::Left);
    const auto* Movement = Walker->GetCharacterMovement();
    const FVector Up = -Movement->GetGravityDirection();
    const double Vertical = Movement->IsFlying() ?
        HeldKeys.Contains(EKeys::SpaceBar) - HeldKeys.Contains(EKeys::C) : 0.;
    const FVector Facing = CombatForward();
    Walker->AddMovementInput((Facing * Forward + Up.Cross(Facing) * Right + Up * Vertical).GetSafeNormal());
}

FVector2D SGHPlanetView::AimPoint() const
{
    if (BuildRotation) return BuildRotation->Point;
    const auto& Geo = GetCachedGeometry();
    if (!IsMouseLook() || HoldingStroke()) return LastPoint;
    // 弓和枪的绘制、预览和发射共用偏上的准星，其他工具仍走视口中心。
    const bool bRanged = Walker.IsValid() && GH::Planet::IsRanged(Walker->HeldItem());
    const FVector2f Anchor(.5f,bRanged ? BowReticleY : .5f);
    return FVector2D(Geo.LocalToAbsolute(FVector2f(Geo.GetLocalSize()) * Anchor));
}

bool SGHPlanetView::IsWorldPoint(FVector2D Position) const
{
    const auto Bar = NavigationBar.Pin();
    const auto Tools = ConstructionBar.Pin();
    const auto Dock = EditingBar.Pin();
    return GetTickSpaceGeometry().IsUnderLocation(Position) &&
        !(Tools && Tools->GetVisibility().IsVisible() && Modes.Building() && (Modes.Action() == EGHBuildAction::Place ||
            Modes.Action() == EGHBuildAction::Shorten || Modes.Action() == EGHBuildAction::Dismantle) &&
            Tools->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(Dock && Modes.Building() && !BlueprintActive() && Dock->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(Blueprints && Blueprints->Browsing() && Blueprints->OverPanel(Position)) &&
        !(Blueprints && Blueprints->OverBadge(Position)) &&
        !(Bar && Bar->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(Hotbar && Hotbar->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(CampButton && CampButton->GetCachedGeometry().IsUnderLocation(Position));
}

bool SGHPlanetView::HasFreeAimPoint() const
{
    return !Modes.BagOpen() && HasAimWeapon() && !Menu->Active() && !IsMouseLook() && (IsHovered() || HasMouseCapture()) &&
        IsWorldPoint(LastPoint);
}

FReply SGHPlanetView::CapturePress()
{
    PointerState.Press();
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

bool SGHPlanetView::BeginToolPress(const FPointerEvent& Mouse)
{
    const bool bLook = IsMouseLook();
    PressPoint = LastPoint = bLook ? AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
    return bLook;
}

FReply SGHPlanetView::FinishToolPress(bool bLook, bool bFreeze)
{
    PointerState.Reset();
    if (bFreeze) return MouseLook(false);
    return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
}

FReply SGHPlanetView::LeaveHome()
{
    auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
    CloseScene();
    ReturnToChart.ExecuteIfBound();
    return Reply;
}

FReply SGHPlanetView::OnMouseButtonDoubleClick(const FGeometry& Geo, const FPointerEvent& Mouse)
{
    if (UsingBuildView() || (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill))
        return OnMouseButtonDown(Geo, Mouse);
    if (BlueprintControlsInput()) return FReply::Handled();
    if (CanAttackWithPointer())
    {
        // 收招前松开又迅速按住右键时，Slate 可能将第二次按下派发为双击。
        const auto Key = Preferences->Resolve(Mouse.GetEffectingButton(),Mouse.GetModifierKeys());
        if (Key == EKeys::LeftMouseButton || (Key == EKeys::RightMouseButton && Walker->HeldItem() == EGHHeldItem::Sword))
            return OnMouseButtonDown(Geo, Mouse);
    }
    return SCompoundWidget::OnMouseButtonDoubleClick(Geo, Mouse);
}

FReply SGHPlanetView::PointerDown(const FPointerEvent& Mouse)
{
    if (PointerState.IsOrbiting()) return FReply::Handled();
    // 指针操作接管当前预览。之后松开旋转键不能再多转一次。
    BuildRotation.Reset();
    const auto Button = Mouse.GetEffectingButton();
    if (Button == EKeys::RightMouseButton && BlueprintActive() && Blueprints->Held()) return MouseLook(IsMouseLook());
    if (UsingBuildView() && (Button == EKeys::RightMouseButton || Button == EKeys::MiddleMouseButton))
    {
        if (Construction.Draft().Stroke && Button == EKeys::RightMouseButton) return CancelConstruction();
        if (PointerState.IsPressed() || HoldingStroke()) return FReply::Handled();
        const bool bLook = IsMouseLook();
        LastPoint = bLook ? AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
        CameraDrag = FCameraDrag{Button,bLook};
        PointerState.Orbit();
        if (IsBuildFlying())
        {
            StopWalkInput();
            PinBuildCamera();
            BuildCamera.ZoomTravel = FVector::ZeroVector;
        }
        return bLook ? FReply::Handled() : SetViewCapture(true);
    }
    if (BlueprintControlsInput())
    {
        if (Button == EKeys::RightMouseButton && !Blueprints->Browsing()) return Blueprints->Back();
        if (Button == EKeys::LeftMouseButton && Blueprints->Aiming() && !Blueprints->Held())
        {
            const bool bLook = BeginToolPress(Mouse);
            if (Blueprints->BeginPress(PressPoint,bLook) && !bLook) return CapturePress();
        }
        return FReply::Handled();
    }
    if (Modes.CampOpen()) return Button == EKeys::RightMouseButton ? ToggleCamp() : FReply::Handled();
    if (Modes.BagOpen())
    {
        if (Button != EKeys::RightMouseButton) return FReply::Handled();
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
        if (EntryDrag().Pressed()) return CancelEntry();
    }
    if (Button == EKeys::LeftMouseButton && CanAttackWithPointer()) return BeginAttack(Mouse);
    if (bWalking && Button == EKeys::RightMouseButton)
    {
        // 钻机作业只由左键控制，右键不打断连续作业。
        if (bDrillHeld) return FReply::Handled();
        if (Construction.Draft().Stroke || PointerState.IsPressed()) return FReply::Handled();
        const bool bPanelOpen = Modes.BagOpen() || (Blueprints && Blueprints->Browsing());
        if (!IsMouseLook() && (bPanelOpen || HasTerrainTool()))
        {
            PointerState.Orbit();
            LastPoint = Mouse.GetScreenSpacePosition();
            // 浏览背包或构件时保留可见光标，普通捕获即可接收窗口外的松键。
            if (bPanelOpen) return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
            return SetViewCapture(true);
        }
        auto Reply = IsMouseLook() ? FReply::Handled() : MouseLook(true);
        if (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Sword && !Modes.Building())
            SetSwordGuard(true);
        else if (CameraDistance <= 850 && HasAimWeapon())
            SetAim(!bAiming || !Preferences->On(Setting::AimToggle));
        return Reply;
    }
    if (Button != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (bWalking && Walker.IsValid() && !Walker->Actions().Allows(EGHMotion::Tool)) return FReply::Handled();
    if (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill)
    {
        const bool bLook = IsMouseLook();
        if (!bLook) PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
        auto Reply = bLook ? FReply::Handled() : CapturePress();
        bDrillHeld = true;
        AimBrush(AimPoint());
        SubmitBrush();
        return Reply;
    }
    if (bWalking && Modes.UsingStrokeTool()) return BeginConstruction(Mouse);
    if (IsMouseLook() || (bWalking && (Modes.Building() || IsShooting())))
    {
        if (!IsMouseLook()) LastPoint = Mouse.GetScreenSpacePosition();
        ApplyTool(AimPoint());
        return FReply::Handled();
    }
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 按下时锁定已经显示的目标。快速移动再按下时，先补算最新鼠标点。
    if (bWalking && (!BrushHit || !BrushHit->Pointer.Equals(PressPoint,.25))) AimBrush(PressPoint);
    return CapturePress();
}

FReply SGHPlanetView::PointerUp(const FPointerEvent& Mouse)
{
    if (CameraDrag) return EndCameraDrag(Mouse);
    const bool bLeft = Mouse.GetEffectingButton() == EKeys::LeftMouseButton;
    const bool bRight = Mouse.GetEffectingButton() == EKeys::RightMouseButton;
    // 临时转镜先归还光标，避免背包提前消费松键。只有发起转镜的右键可以结束捕获。
    if (PointerState.IsOrbiting())
    {
        if (!bRight) return FReply::Handled();
        PointerState.Reset();
        auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
        if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
        return Reply;
    }
    if (bDrillHeld && bLeft)
    {
        bDrillHeld = false;
        if (!PointerState.IsPressed()) return FReply::Handled();
        PointerState.Reset();
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (BlueprintControlsInput())
    {
        if (!bLeft || !Blueprints->Held()) return FReply::Handled();
        const bool bLook = IsMouseLook();
        if (!bLook) LastPoint = Mouse.GetScreenSpacePosition();
        return FinishToolPress(bLook, Blueprints->EndPress());
    }
    if (bRight && GuardLife)
    {
        SetSwordGuard(false);
        return FReply::Handled();
    }
    if (bLeft && (bBowHeld || Melee.IsHeld())) return EndAttack(Mouse);
    if (Modes.CampOpen()) return FReply::Handled();
    if (Modes.BagOpen())
    {
        if (EntryDrag().Pressed() && bLeft) return DropEntry(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if (bWalking && bRight)
    {
        if (!Preferences->On(Setting::AimToggle)) SetAim(false);
        return FReply::Handled();
    }
    if (!bLeft) return FReply::Unhandled();
    if (Construction.Draft().Stroke) return EndConstruction(Mouse);
    if (IsMouseLook()) return FReply::Handled();
    if (bWalking && !Modes.Building() && HasMouseCapture() &&
        PointerState.CanClick((Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared()))
    {
        SubmitBrush();
    }
    PointerState.Reset();
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SGHPlanetView::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (BuildRotation)
    {
        auto Reply = FReply::Handled();
        if (!IsMouseLook() && !FApp::IsUnattended() &&
            !BuildRotation->Point.Equals(FVector2D(Mouse.GetScreenSpacePosition()), 1.))
            Reply.SetMousePos(BuildRotation->Point.IntPoint());
        return Reply;
    }
    if (Modes.CampOpen()) return FReply::Unhandled();
    if (Modes.BagOpen() && !PointerState.IsOrbiting())
    {
        if (!EntryDrag().Pressed()) return FReply::Unhandled();
        UpdateEntryDrag(Mouse.GetScreenSpacePosition());
        // 每帧只在 Tick 计算最后一次移动的预览，避免高回报率鼠标重复求解同一片积木。
        return FReply::Handled();
    }
    if (HoldingStroke())
    {
        // 捕获切换时的零位移悬停不能改写按下后真实拖动过的终点。
        if (FVector2D(Mouse.GetCursorDelta()).IsNearlyZero()) return FReply::Handled();
        // 环视模式没有系统光标，累计鼠标位移作为屏幕上的扫掠终点。
        LastPoint = IsMouseLook() ? LastPoint + FVector2D(Mouse.GetCursorDelta()) : FVector2D(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if (CameraDrag && Walker.IsValid())
    {
        FVector2D Delta = Mouse.GetCursorDelta();
        if (Delta.IsNearlyZero()) return FReply::Handled();
        if (!CameraDrag->bMoved)
        {
            CameraDrag->Travel += Delta;
            if (!GH::Building::FBuildGesture::Moved(FVector2D::ZeroVector,CameraDrag->Travel,
                GH::Debug::Read(Walker->GetWorld(),EGHParam::BuildPixels),Preferences->Get(Setting::Scale)))
                return FReply::Handled();
            CameraDrag->bMoved = true;
            Delta = CameraDrag->Travel;
            if (!IsBuildFlying()) PinBuildCamera();
        }
        if (CameraDrag->Button == EKeys::MiddleMouseButton) PanBuildCamera(Delta);
        else RotateView(Delta);
        return FReply::Handled();
    }
    // 放开转镜键后沿用原落点，直到玩家主动移动鼠标。Slate 会在归还捕获时合成零位移事件。
    if (BuildFocus.FollowsCamera() && !FVector2D(Mouse.GetCursorDelta()).IsNearlyZero() &&
        (IsMouseLook() || LastPoint.IntPoint() != FVector2D(Mouse.GetScreenSpacePosition()).IntPoint()))
        UnlockPlacement();
    if ((IsMouseLook() || PointerState.IsOrbiting()) && Walker.IsValid())
    {
        RotateView(Mouse.GetCursorDelta());
        return FReply::Handled();
    }
    if (PointerState.IsPressed() && (Modes.Building() || (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Bow)))
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (!HasMouseCapture())
    {
        // Slate 在释放捕获后会合成悬停。没有实际位移时沿用准星或临时转镜前的光标位置。
        if ((HasTerrainTool() || Modes.Building() || BlueprintControlsInput()) && FVector2D(Mouse.GetCursorDelta()).IsNearlyZero())
            return FReply::Unhandled();
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Unhandled();
    }
    if (bDrillHeld)
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    PointerState.Move((Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared());
    if (HasTerrainTool())
    {
        // 自由光标左键移动超过容差只取消本次点击，不会同时转动相机。
        if (PointerState.IsDragging()) LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (bWalking && !PointerState.IsDragging()) return FReply::Handled();
    const FVector2D Delta = Mouse.GetScreenSpacePosition() - LastPoint;
    LastPoint = Mouse.GetScreenSpacePosition();
    if (bWalking && Walker.IsValid())
    {
        RotateView(Delta);
        return FReply::Handled();
    }
    const double Speed = FMath::Min(.28, Altitude * .002);
    Yaw = FRotator::NormalizeAxis(Yaw + Delta.X * Speed);
    Pitch = FRotator::NormalizeAxis(Pitch + Delta.Y * Speed);
    UpdateCamera();
    return FReply::Handled();
}

FReply SGHPlanetView::OnMouseWheel(const FGeometry&, const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (!HasMouseCapture() && Blueprints && Blueprints->Browsing() && Blueprints->OverPanel(Mouse.GetScreenSpacePosition()))
        return FReply::Handled();
    if (BuildRotation)
    {
        const int32 Degrees = Mouse.IsShiftDown() ? 1 : 15;
        if (Mouse.GetWheelDelta()) RotateBuild(Mouse.GetWheelDelta() > 0 ? Degrees : -Degrees);
        return FReply::Handled();
    }
    if (UsingBuildView())
    {
        if (HoldingStroke()) return FReply::Handled();
        if (CameraDrag) CameraDrag->bMoved = true;
        if (!IsBuildFlying()) PinBuildCamera();
        return ZoomCamera(Mouse.GetWheelDelta());
    }
    if (EntryDrag().Pulling()) return ZoomCamera(Mouse.GetWheelDelta());
    const auto Wheel=Mouse.GetWheelDelta()>0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
    if (!Modes.PanelOpen() && Preferences->Resolve(Wheel,Mouse.GetModifierKeys()).IsValid())
    {
        auto Reply=Dispatch(Wheel,Mouse,true,&Mouse);
        Dispatch(Wheel,Mouse,false,&Mouse);
        return Reply;
    }
    if (BlueprintControlsInput() || Modes.CampOpen()) return FReply::Handled();
    if (Modes.BagOpen())
    {
        if (auto Pack = PackWidget.Pin(); Pack && Pack->Wheel(Mouse.GetWheelDelta())) return FReply::Handled();
        return FReply::Handled();
    }
    if (bWalking)
    {
        if (HasTerrainTool() && Mouse.IsShiftDown())
        {
            if ((!PointerState.IsPressed() || bDrillHeld) && Mouse.GetWheelDelta() != 0)
            {
                const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem()).GetValue();
                auto& Brush = Brushes[uint8(Tool)];
                const int32 Step = Mouse.GetWheelDelta() > 0 ? 1 : -1;
                Brush.HalfMeters = uint8(FMath::Clamp<int32>(Brush.HalfMeters+Step,FTerrainBrush::MinSteps,Brush.MaxSteps()));
                if (!IsMouseLook() && !PointerState.IsOrbiting()) LastPoint = Mouse.GetScreenSpacePosition();
                AimBrush(AimPoint());
            }
            return FReply::Handled();
        }
        if (bAiming || Construction.Draft().Stroke || (PointerState.IsPressed() && HasTerrainTool())) return FReply::Handled();
    }
    return ZoomCamera(Mouse.GetWheelDelta());
}

bool SGHPlanetView::HandleMovementKey(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (Key == EKeys::LeftShift || Key == EKeys::RightShift)
    {
        if (IsBuildLocked()) return true;
        HeldKeys.Add(Key);
        if (!Event.IsRepeat() && Preferences->On(Setting::SprintToggle)) bSprintLocked=!bSprintLocked;
        Walker->SetSprinting(bSprintLocked || !Preferences->On(Setting::SprintToggle) || bRunLocked);
        return true;
    }
    if ((Key == EKeys::C || Key == EKeys::SpaceBar) && Walker->GetCharacterMovement()->IsFlying())
    {
        HeldKeys.Add(Key);
        return true;
    }
    if (Key == EKeys::C)
    {
        if (!Event.IsRepeat() && !Construction.Draft().Stroke && Walker->GetTraversal() == EGHTraversal::None && !Walker->Mount().IsMounted())
        {
            if (Walker->GetCharacterMovement()->bWantsToCrouch) Walker->UnCrouch();
            else if (Walker->GetCharacterMovement()->IsMovingOnGround())
            {
                SlideInputFrame = GFrameCounter;
                Walker->Crouch();
            }
        }
        return true;
    }
    if (Key == EKeys::SpaceBar)
    {
        if (!Walker->Actions().Allows(EGHMotion::Jump)) return true;
        if (Walker->bIsCrouched)
        {
            Walker->UnCrouch();
            return true;
        }
        if (!Event.IsRepeat() && Walker->GetCharacterMovement()->IsMovingOnGround()) Walker->Jump();
        return true;
    }
    if (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right)
    {
        if (!CameraDrag && BuildCamera.Active())
        {
            BuildCamera.Reset();
            if (!IsBuildLocked()) UnlockPlacement();
        }
        if (!Event.IsRepeat() && (Key==EKeys::W || Key==EKeys::S))
        {
            const auto Now=FPlatformTime::Seconds();
            bRunLocked=Key==EKeys::W && Preferences->On(Setting::AutoRun) && !bRunLocked && Now-LastForward<.32;
            LastForward=Key==EKeys::W && !bRunLocked ? Now : -1.;
            Walker->SetSprinting(bRunLocked || bSprintLocked ||
                (!Preferences->On(Setting::SprintToggle) &&
                 (HeldKeys.Contains(EKeys::LeftShift) || HeldKeys.Contains(EKeys::RightShift))));
        }
        HeldKeys.Add(Key);
        return true;
    }
    return false;
}

FReply SGHPlanetView::KeyDown(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (bNetworkPlayer && bWalking && Key == EKeys::B && (!BlueprintActive() || !Blueprints->Typing()))
        return Event.IsRepeat() ? FReply::Handled() : ToggleConstruction();
    if (IsBuildFlying())
    {
        if (Key == EKeys::Home || Key == EKeys::Escape)
        {
            ResetBuildView();
            return MouseLook(false);
        }
        // 移动键由镜头逐帧读取。阻止 Q/E、冲刺和切换工具穿透到角色或组合面板。
        CameraDrag->bMoved = true;
        return FReply::Handled();
    }
    if (HandleRotationKey(Event)) return FReply::Handled();
    if (BuildCamera.bDetached && (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Q || Key == EKeys::E || Key == EKeys::LeftShift || Key == EKeys::RightShift ||
        Key == EKeys::SpaceBar || Key == EKeys::C || Key == EKeys::LeftControl || Key == EKeys::RightControl ||
        Key == EKeys::L || Key == EKeys::H)) return FReply::Handled();
    if (UsingBuildView() && Key == EKeys::F)
    {
        if (!Event.IsRepeat() && RotationTarget())
        {
            if (IsBuildLocked()) UnlockPlacement();
            else BuildFocus.Lock();
        }
        return FReply::Handled();
    }
    if (IsBuildLocked() && Key == EKeys::Escape && RotationTarget())
    {
        if (!Event.IsRepeat()) UnlockPlacement();
        return FReply::Handled();
    }
    if (UsingBuildView() && (Key == EKeys::P || Key == EKeys::Home || Key == EKeys::V) && !Event.IsRepeat())
        ResetBuildView();
    if (Modes.UsingTool() && Key == EKeys::Escape)
        return Event.IsRepeat() ? FReply::Handled() : CancelConstruction();
    if (Construction.Draft().Frozen && Modes.UsingTool() && Key == EKeys::Enter)
        return Event.IsRepeat() ? FReply::Handled() : ConfirmStock();
    // 优先释放环视或临时转镜，避免同一次 Esc 又返回组合上级或打开菜单。
    if (Key == EKeys::Escape && (IsMouseLook() || PointerState.IsOrbiting()))
        return Event.IsRepeat() ? FReply::Handled() : MouseLook(false);
    // 地表、背包和建造目录共用数字键映射。
    if (ShowsHotbar() && (!BlueprintActive() || !Blueprints->Typing()))
    {
        static const FKey Digits[] = {EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,
            EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero};
        static_assert(UE_ARRAY_COUNT(Digits) == GH::Pack::FHotbar::Count);
        const int32 Slot = MakeArrayView(Digits).IndexOfByKey(Key);
        if (Slot != INDEX_NONE) return Event.IsRepeat() ? FReply::Handled() : UseHotbar(Slot);
    }
    if (BlueprintActive())
    {
        if (!Blueprints->Browsing() && !Blueprints->Typing() && !Event.IsRepeat() &&
            (Key == EKeys::Tab || Key == EKeys::I || Key == EKeys::J))
        {
            Blueprints->Close();
            return Key == EKeys::J ? ToggleCamp() : ToggleBag();
        }
        FReply Reply = Blueprints->Key(Event);
        if (Reply.IsEventHandled()) return Reply;
    }
    if (Modes.UsingTool() && Key == EKeys::Z)
    {
        if (!Event.IsRepeat()) Construction.Alignment.HoldFree(true);
        return FReply::Handled();
    }
    if (bWalking && (Key == EKeys::LeftAlt || Key == EKeys::RightAlt) && !Event.IsRepeat() &&
        Modes.Placing() && !Modes.BagOpen())
        return AlignBuild(GH::Building::EAlignmentCommand::Auto);
    // 移动键在背包和拖放期间仍交给角色，Ctrl 留给物品拆分。
    if (bWalking && Walker.IsValid() && !Modes.CampOpen() && HandleMovementKey(Event)) return FReply::Handled();
    // 组合瞄准只透传移动和视角键，不能同时发动武器、疾步或翻滚。
    if (BlueprintControlsInput() && Key != EKeys::Home && Key != EKeys::P) return FReply::Handled();
    if (bWalking && Walker.IsValid() && bNetworkPlayer && Key == EKeys::L && !Event.IsRepeat())
    {
        if (!Melee.QueueDash()) Walker->Actions().Input(EGHMotion::Dash);
        return FReply::Handled();
    }
    if (EntryDrag().Pressed())
    {
        if (Key == EKeys::Escape || Key == EKeys::Tab || Key == EKeys::I)
            return CancelEntry();
        return FReply::Handled();
    }
    if (bNetworkPlayer && bWalking && !Modes.BagOpen() && !Event.IsRepeat())
    {
        if (Key == EKeys::F9 && !Modes.CampOpen() && !Modes.Building() && Walker.IsValid())
        {
            if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>()) NotifyMelee(FX->CycleComfort());
            return FReply::Handled();
        }
        if (Key == EKeys::J || (Modes.CampOpen() && Key == EKeys::Escape)) return ToggleCamp();
        if (Key == EKeys::H && Walker.IsValid())
        {
            if (auto* Journey = Player->FindComponentByClass<UGHJourney>())
                Journey->Send(Walker->Mount().IsMounted() ? EGHAction::Dismount : EGHAction::Mount);
            return FReply::Handled();
        }
    }
    // 营地面板打开时也允许躲避反击。
    if (Modes.CampOpen() && Key != EKeys::LeftControl && Key != EKeys::RightControl) return FReply::Handled();
    if (Modes.BagOpen() && Key == EKeys::Escape)
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
    if (bWalking && !Modes.BagOpen() && Key == EKeys::F && !Event.IsRepeat())
    {
        if (auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>())
            if (auto* Item = Bag->NearestItem())
            {
                const int32 Request = Walker->Ranged().BowRequest();
                CancelBowInput();
                Walker->ServerPickUp(Item,Request);
            }
        return FReply::Handled();
    }
    if (bWalking && !Modes.BagOpen() && Key == EKeys::Q && !Event.IsRepeat() && CycleCombatTarget())
        return FReply::Handled();
    if (bWalking && !Modes.BagOpen() && Key == EKeys::E && !Event.IsRepeat())
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Bag && Bag->CanAccessChest())
            return ToggleBag(GH::Pack::EPage::Chest);
    }
    if (bWalking && (Key == EKeys::I || Key == EKeys::Tab || (Modes.BagOpen() && Key == EKeys::Escape)))
        return Event.IsRepeat() ? FReply::Handled() : ToggleBag();
    if (Modes.BagOpen())
    {
        const auto Pack = PackWidget.Pin();
        if (Event.IsRepeat() || !bNetworkPlayer || !Pack || Pack->BlocksHotbar()) return FReply::Handled();
        using GH::Pack::EEntry;
        if (Key == EKeys::X) return UseEntry(EEntry::Empty,true);
        if (Key == EKeys::T) return UseEntry(EEntry::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (Key != EKeys::K && Key != EKeys::U) return FReply::Handled();
    }
    if (bNetworkPlayer && bWalking && !Event.IsRepeat() && (Key == EKeys::K || Key == EKeys::U))
        return UseEntry(Key == EKeys::K ? GH::Pack::EEntry::Sword : GH::Pack::EEntry::Bow);
    if (Key == EKeys::Escape)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        if (LockedEncounter)
        {
            SetCombatTarget(nullptr);
            return FReply::Handled();
        }
        if (Construction.Draft().Stroke) return MouseLook(IsMouseLook());
        Modes.OpenSettings(IsMouseLook(),Preferences->On(Setting::Cursor));
        InterruptInput(GH::Planet::EInputLoss::SwitchMode);
        Menu->Open();
        return FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock().SetUserFocus(Menu.ToSharedRef());
    }
    if (Key == EKeys::M && !Event.IsRepeat()) return LeaveHome();
    if (Key == EKeys::Home && !bWalking && !Event.IsRepeat()) return ToggleLanding();
    if (!bWalking || !Walker.IsValid()) return FReply::Unhandled();
    if (Key == EKeys::P && !Event.IsRepeat()) return MouseLook(!IsMouseLook());
    if (Key == EKeys::V)
    {
        SetAim(false);
        const auto Size = GetCachedGeometry().GetLocalSize();
        const double AspectRatio = Size.X / FMath::Max(1.f, float(Size.Y));
        CameraDistance = Terrain->Radius()*100 * FMath::Max(4.5,1.3*FMath::Sqrt(1+AspectRatio*AspectRatio));
        return FReply::Handled();
    }
    if (Key == EKeys::Home)
    {
        CameraDistance = DefaultDistance;
        Elevation = DefaultElevation;
        return FReply::Handled();
    }
    if (!Modes.Building() && Key == EKeys::X && !Event.IsRepeat())
        return UseEntry(GH::Pack::EEntry::Empty);
    if (Key == EKeys::R && !Modes.Building() && !Event.IsRepeat()) return ReloadWeapon();
    if (Modes.Building() && !Event.IsRepeat())
    {
        if (Key == EKeys::T) return UseEntry(GH::Pack::EEntry::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (Modes.Action() == EGHBuildAction::Winch)
        {
            if (Key == EKeys::R) return ControlWinch(EGHBuildAction::Reel);
            if (Key == EKeys::X) return ControlWinch(EGHBuildAction::Release);
        }
        if (Key == EKeys::R && Modes.Action() == EGHBuildAction::StrikeJoint) return NextJoint();
    }
    if (Key == EKeys::LeftControl || Key == EKeys::RightControl)
    {
        if (Modes.Building()) return FReply::Handled();
        if (!Event.IsRepeat() && !Construction.Draft().Stroke && (!PointerState.IsPressed() || bBowHeld) && Walker->GetTraversal() == EGHTraversal::None &&
            Walker->GetCharacterMovement()->IsMovingOnGround() && !Walker->bIsCrouched)
        {
            if (Melee.HasRequest() && Walker->RollCooldown() > 0.f)
                NotifyMelee(INVTEXT("翻滚冷却中，仍可松手出招"));
            else
            {
                SetAim(false);
                Walker->Actions().Input(EGHMotion::Roll);
                if (Melee.HasRequest() && !Walker->HasPendingRoll() && !Walker->Actions().View().bHasBuffer)
                    NotifyMelee(INVTEXT("当前动作尚不能翻滚"));
            }
        }
        return FReply::Handled();
    }
    return FReply::Unhandled();
}

FReply SGHPlanetView::KeyUp(FKey Key)
{
    if (Key == EKeys::R && BuildRotation)
    {
        const bool bTap = FPlatformTime::Seconds() <= BuildRotation->TapUntil;
        BuildRotation.Reset();
        if (bTap) RotateBuild(90);
        else if (BlueprintActive()) Blueprints->RefreshRotation();
        return FReply::Handled();
    }
    if (Key == EKeys::Z)
    {
        Construction.Alignment.HoldFree(false);
        if (Blueprints) Blueprints->HoldFree(false);
        return FReply::Handled();
    }
    if (bWalking && Key == EKeys::Escape) return FReply::Handled();
    if (bWalking && Walker.IsValid() && Key == EKeys::SpaceBar)
    {
        HeldKeys.Remove(EKeys::SpaceBar);
        Walker->StopJumping();
        return FReply::Handled();
    }
    if (!HeldKeys.Remove(Key)) return FReply::Unhandled();
    if (Walker.IsValid() && !bRunLocked && !bSprintLocked && !HeldKeys.Contains(EKeys::LeftShift) && !HeldKeys.Contains(EKeys::RightShift))
        Walker->SetSprinting(false);
    return FReply::Handled();
}

void SGHPlanetView::CloseScene()
{
    if (Blueprints) Blueprints->Close();
    Modes = {};
    SyncBuildSession();
    InterruptInput(GH::Planet::EInputLoss::SwitchMode);
    if (SpawnHandle.IsValid() && Player.IsValid() && Player->GetWorld())
    {
        Player->GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle);
        SpawnHandle.Reset();
    }
    if (Walker.IsValid())
    {
        Walker->Hands().PreviewCarry(false);
        Walker->GetMesh()->SetHiddenInGame(false,true);
    }
    if (Scene.IsValid() && !bNetworkPlayer)
    {
        auto* State = Scene->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (State && State->Home().Scene() == Scene.Get()) State->Home().Close();
        Scene.Reset();
    }
    Walker.Reset();
    bWalking = false;
    if (Camera.IsValid())
    {
        if (Player.IsValid() && PreviousView.IsValid())
        {
            Player->SetViewTarget(PreviousView.Get());
        }
        Camera->Destroy();
        Camera.Reset();
    }
}

SGHPlanetView::~SGHPlanetView()
{
    FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
    CloseScene();
}
