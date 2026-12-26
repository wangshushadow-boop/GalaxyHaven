#include "Planet/SGHPlanetView.h"
#include "Settings/SGHSettingsMenu.h"
#include "Engine/LocalPlayer.h"
#include "Widgets/SOverlay.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHMeleeContact.h"
#include "Inventory/SGHHotbar.h"
#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildText.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHHomeBuilding.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/SGHFieldPack.h"
#include "Combat/GHTrainingBeast.h"
#include "Planet/GHWildBeast.h"
#include "Journey/GHJourney.h"
#include "Planet/GHFallenRock.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Camera/CameraActor.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Layout/WidgetPath.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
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
            Window->GetOnWindowDeactivatedEvent().AddSP(this, &SGHPlanetView::ClearWalkInput, true);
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
        Terrain = State->GetHomeTerrain();
        Scene = State->OpenHome();
    }
    if (Scene.IsValid())
    {
        if (bNetworkPlayer)
        {
            auto* World = Controller->GetWorld();
            for (auto* Character : TActorRange<AGHPlanetCharacter>(World)) DressExplorer(Character);
            SpawnHandle = World->AddOnActorSpawnedHandler(
                FOnActorSpawned::FDelegate::CreateSP(this, &SGHPlanetView::DressExplorer));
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
            for (const auto& Piece : State->GetHomePieces())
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
        if (bCampOpen || (BlueprintActive() && !Blueprints->Aiming())) return EMouseCursor::Default;
        if (bBagOpen) return bPulling ? EMouseCursor::None : EMouseCursor::Default;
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

void SGHPlanetView::DressExplorer(AActor* Actor)
{
    if (auto* Character = Cast<AGHPlanetCharacter>(Actor))
        if (!GH::Planet::FExplorerSuit::Dress(*Character)) bCharacterFailed = true;
}

void SGHPlanetView::Tick(const FGeometry& Geometry, double, float DeltaSeconds)
{
    if (DeltaSeconds > 0.f)
        SmoothedFPS = FMath::FInterpTo(SmoothedFPS,1.f / DeltaSeconds,DeltaSeconds,4.f);
    if (BlueprintActive() && !Walker.IsValid()) Blueprints->Close();
    if (PressedEntry)
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || !Pack->DragValid() || !Walker.IsValid()) AbortEntryDrag();
    }
    if (Hotbar && bWalking)
        Hotbar->Refresh(ActiveEntry(), bBuilding && ActionMode == EGHBuildAction::Place ? PartSpec : FGHPartSpec{});
    UpdateCombatInput();
    // 联机接管角色时，延迟到达的视角切换可能把本地相机换回角色。
    if (bNetworkPlayer && Camera.IsValid() && Player.IsValid() && Player->GetViewTarget() != Camera.Get())
        Player->SetViewTarget(Camera.Get());
    if (bNetworkPlayer && Camera.IsValid())
        Buildings.UpdateWinches(*Camera.Get(), TerrainMaterial.Get());
    if (Walker.IsValid())
    {
        // 目录、方材和组合之间切换仍是同一次建造。角色只在进出时发送请求。
        Walker->SetBuildMode(bWalking && (bBuilding || BlueprintActive()));
        Suit.UpdateShadow(*Walker.Get());
        using GH::Pack::EEntry;
        const bool bDragMaterial = PressedEntry && *PressedEntry != EEntry::Soil &&
            GH::Pack::Draggable(*PressedEntry);
        const bool bPlaceMode = ActionMode == EGHBuildAction::Place;
        Walker->Hands().PreviewCarry(bWalking && !bCampOpen && (bPulling ? bDragMaterial : bBuilding && bPlaceMode));
        if (bWalking)
        {
            UpdateWalking(DeltaSeconds);
            UpdateSection();
            return;
        }
    }
    Construction.Section.Restore();
    UpdateSceneCamera(Geometry);
}

void SGHPlanetView::UpdateWalking(float DeltaSeconds)
{
    // 拖动和旋转共用按下时的视点，避免相机跟随或缩放让拼接点漂移。
    if (bDrillHeld && (!HasMouseCapture() || !HasKeyboardFocus() || bBuilding ||
        Walker->HeldItem() != EGHHeldItem::Drill || Walker->GetTraversal() != EGHTraversal::None))
        bDrillHeld = false;
    const bool bHoldingBrush = PointerState.IsPressed() && !bDrillHeld && !bBuilding && !PointerState.IsDragging() && BrushHit.IsSet();
    if (BuildRotation && !RotationTarget()) BuildRotation.Reset();
    bool bHoldView = BuildRotation || StrokeStart || bHoldingBrush || (BlueprintActive() && Blueprints->Held());
    if (UsingBuildView() && Camera.IsValid() && (bHoldView || BuildPin != EBuildPin::None || Construction.Anchor || Construction.Frozen))
    {
        // F10 缩小范围或专服校正球心后，不再沿越界的旧视点提交。
        const auto Area = Walker->GetBuildArea();
        if (BuildPin != EBuildPin::None && Construction.Focus && !Area.Contains(Construction.Focus->Eye))
            UnlockPlacement();
        if ((Construction.Anchor && !Area.Contains(Construction.Anchor->Eye)) ||
            (Construction.Frozen && !Area.Contains(Construction.Frozen->Eye)))
            Construction.ResetIntent();
        if (bHoldView && !Area.Contains(Camera->GetActorLocation()))
        {
            PointerState.CancelClick();
            StrokeStart.Reset();
            BuildRotation.Reset();
            if (Blueprints) Blueprints->CancelPress();
            bHoldView = false;
        }
    }
    if (!bHoldView)
        FollowCharacter(DeltaSeconds);
    UpdateAimFeedback(DeltaSeconds);
    UpdateBuildFeedback(DeltaSeconds);

    if (Menu->Active()) return;
    // 只复用帧刷新。按下、松开、确认等输入事件始终重新求解。
    TGuardValue<bool> PassivePreview(bPassivePreview,true);
    if (Blueprints) Blueprints->Update();
    if (bCampOpen || (BlueprintActive() && !Blueprints->Aiming())) return;
    if (!bBagOpen && FPlatformTime::Seconds() >= NextPickupScan)
    {
        NextPickupScan = FPlatformTime::Seconds() + .2;
        if (auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>()) NearbyItem = Bag->NearestItem();
    }
    // 背包只接管指针。移动与相机继续更新，场景操作仅允许主动拖出的物品预览。
    const bool bTraversing = Walker->GetTraversal() != EGHTraversal::None;
    if (bBagOpen)
    {
        if (bPulling) AimEntry(LastPoint);
    }
    else if (!bTraversing && !BlueprintActive() && Walker->Actions().Allows(EGHMotion::Tool))
    {
        if (!bHoldingBrush && (HasKeyboardFocus() || !HasTerrainTool())) AimBrush(AimPoint(), false);
        if (bDrillHeld && FPlatformTime::Seconds() >= NextDrill) SubmitBrush();
    }
    else
    {
        if (bTraversing) SetAim(false);
        StrokeStart.Reset();
        ClearBuildPreview();
        ClearBrush();
    }
    if (!bTraversing && !IsBuildFlying() && !BuildCamera.bDetached) ApplyWalkInput();
}

void SGHPlanetView::UpdateBuildFeedback(float DeltaSeconds)
{
    HitFlash = FMath::Max(0.f, HitFlash - DeltaSeconds);
    const auto& Reply = Walker->GetBuildReply();
    if (Placements.Pending())
    {
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const int32 SceneRevision = State && State->IsBuildingReady() ? State->GetBuildRevision() : INDEX_NONE;
        const int32 InventoryRevision = Bag ? Bag->GetSnapshot().Revision : INDEX_NONE;
        if (Placements.Poll(Reply, SceneRevision, InventoryRevision, FPlatformTime::Seconds()))
            Walker->ServerQueryBuild(Placements.Pending());
    }
    if (PendingShot && Reply.Operation >= PendingShot)
    {
        if (Reply.Operation == PendingShot && Reply.Action == EGHBuildAction::Block &&
            Reply.Result == GH::Building::EPlacement::Ready && !Reply.bReplay)
            HitFlash = .16f;
        PendingShot = 0;
    }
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
    if (!IsMouseLook() || StrokeStart) return LastPoint;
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
        !(Tools && Tools->GetVisibility().IsVisible() && bBuilding && (ActionMode == EGHBuildAction::Place ||
            ActionMode == EGHBuildAction::Shorten || ActionMode == EGHBuildAction::Dismantle) &&
            Tools->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(Dock && bBuilding && !BlueprintActive() && Dock->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(Blueprints && Blueprints->OverBadge(Position)) &&
        !(Bar && Bar->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(Hotbar && Hotbar->GetCachedGeometry().IsUnderLocation(Position)) &&
        !(CampButton && CampButton->GetCachedGeometry().IsUnderLocation(Position));
}

bool SGHPlanetView::HasFreeAimPoint() const
{
    return !bBagOpen && HasAimWeapon() && !Menu->Active() && !IsMouseLook() && (IsHovered() || HasMouseCapture()) &&
        IsWorldPoint(LastPoint);
}

bool SGHPlanetView::CanAttackWithPointer() const
{
    if (!bWalking || !bNetworkPlayer || bBuilding || !Walker.IsValid() || !Player.IsValid()) return false;
    const auto Item = Walker->HeldItem();
    return GH::Planet::IsRanged(Item) || (IsMouseLook() && GH::Planet::CanMelee(Item));
}

FReply SGHPlanetView::CapturePress()
{
    PointerState.Press();
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

void SGHPlanetView::ResetPointerInput()
{
    CameraDrag.Reset();
    BuildRotation.Reset();
    bDrillHeld = false;
    if (Blueprints) Blueprints->CancelPress();
    SetSwordGuard(false);
    PointerState.Reset();
    SetAim(false);
    StrokeStart.Reset();
    ClearBuildPreview();
}

FReply SGHPlanetView::MouseLook(bool bEnable)
{
    if (!bEnable || bBuilding || (bBowHeld && PointerState.IsPressed()))
    {
        if (LockedEncounter) SetCombatTarget(nullptr);
        CancelMelee();
        CancelBowInput();
    }
    const bool bUnlock = !bEnable && !bBagOpen && (IsMouseLook() || PointerState.IsOrbiting());
    if (bUnlock) LastPoint = AimPoint();
    ResetPointerInput();
    auto Reply = SetViewCapture(bEnable);
    if (bUnlock && !FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
    return Reply;
}

FReply SGHPlanetView::SetViewCapture(bool bEnable)
{
    auto Reply = FReply::Handled().SetUserFocus(SharedThis(this));
    if (!bEnable) return Reply.ReleaseMouseCapture().ReleaseMouseLock();
    // 后台自动化仅在 Slate 内捕获，避免锁定开发者的系统光标。
    if (FApp::IsUnattended()) return Reply.CaptureMouse(SharedThis(this));
    return Reply.UseHighPrecisionMouseMovement(SharedThis(this)).LockMouseToWidget(SharedThis(this));
}

FReply SGHPlanetView::ToggleCamp()
{
    if (BlueprintActive() || !bWalking || !bNetworkPlayer || bBagOpen || !Player.IsValid()) return FReply::Handled();
    if (!bCampOpen)
    {
        auto* Journey = Player->FindComponentByClass<UGHJourney>();
        if (!Journey) return FReply::Handled();
        if (!IsValid(Journey->State().Camp)) Journey->Send(EGHAction::Open);
        bResumeLook = IsMouseLook();
        Construction.ResetIntent();
        ClearWalkInput();
    }
    bCampOpen = !bCampOpen;
    return MouseLook(!bCampOpen && bResumeLook);
}

bool SGHPlanetView::BlueprintActive() const
{
    return Blueprints && Blueprints->Active();
}

FReply SGHPlanetView::OpenBlueprints()
{
    if (!bNetworkPlayer || (!bBagOpen && !bBuilding) || !Walker.IsValid() || !Blueprints ||
        PressedEntry || StrokeStart || Placements.Pending()) return FReply::Handled();
    if (!bBagOpen) bResumeLook = IsMouseLook();
    ClearWalkInput();
    ClearBuildPreview();
    Walker->Equip(EGHHeldItem::Empty);
    PendingShot = 0;
    return Blueprints->Open(true);
}

void SGHPlanetView::EndBuildMode()
{
    bBuilding = false;
    if (Walker.IsValid()) Walker->SetBuildMode(false);
}

FReply SGHPlanetView::ToggleConstruction()
{
    if (!bNetworkPlayer || !bWalking || !Walker.IsValid() || !Blueprints || PressedEntry) return FReply::Handled();
    if (BlueprintActive() && !Blueprints->Quick()) return Blueprints->Exit();
    if (!bBagOpen && !bCampOpen && !BlueprintActive()) bResumeLook = IsMouseLook();
    if (Blueprints->Quick())
    {
        BuildRotation.Reset();
        ResetBuildView(true);
        return Blueprints->Open();
    }
    if (bCampOpen) ToggleCamp();
    SelectedDesign = {};
    if (bBagOpen) ToggleBag();
    ClearWalkInput();
    const double PreviousLength = ActionMode == EGHBuildAction::Place ? Construction.LengthCm : 0.;
    SetBuildAction(EGHBuildAction::Place);
    Construction.LengthCm = PreviousLength;
    Walker->Equip(EGHHeldItem::Empty);
    return Blueprints->Open();
}

FReply SGHPlanetView::CancelConstruction()
{
    const bool bContinue = StrokeStart || Construction.Frozen || Construction.Anchor;
    ResetBuildView(bContinue);
    Construction.ResetIntent();
    SurfacePoint.Reset();
    ClearBuildPreview();
    if (!bContinue) EndBuildMode();
    return MouseLook(false);
}

FReply SGHPlanetView::ToggleBag(GH::Pack::EPage Page)
{
    if (BlueprintActive()) return FReply::Handled();
    if (!bBagOpen)
    {
        bResumeLook = IsMouseLook();
        ResetBuildView();
        Construction.ResetIntent();
        InputBindings.ReleasePointer([this](FKey Key) { KeyUp(Key); });
        CancelAttacks(GH::Planet::EInputLoss::OpenBag);
        ResetPointerInput();
        ClearBrush();
        if (auto Pack = PackWidget.Pin()) Pack->Open(Page);
    }
    else if (auto Pack = PackWidget.Pin()) Pack->ResetDrag();
    BagNotice = FText::GetEmpty();
    if (bBagOpen && SelectedDesign.IsDesign())
    {
        const auto Choice = SelectedDesign;
        SelectedDesign = {};
        auto Reply = UseDesign(Choice);
        if (bBagOpen && Hotbar) Hotbar->SetActiveDesign({});
        return Reply;
    }
    bBagOpen = !bBagOpen;
    return SetViewCapture(!bBagOpen && bResumeLook);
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
    if (BlueprintActive()) return FReply::Handled();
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
    if (BlueprintActive() && Blueprints->Held() && Mouse.GetEffectingButton() == EKeys::RightMouseButton)
    {
        Blueprints->CancelPress();
        return MouseLook(IsMouseLook());
    }
    const auto Button = Mouse.GetEffectingButton();
    if (UsingBuildView() && (Button == EKeys::RightMouseButton || Button == EKeys::MiddleMouseButton))
    {
        if (StrokeStart && Button == EKeys::RightMouseButton) return CancelConstruction();
        if (PointerState.IsPressed() || StrokeStart || (BlueprintActive() && Blueprints->Held())) return FReply::Handled();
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
    if (BlueprintActive()) return Blueprints->Press(Mouse);
    if (bCampOpen) return Mouse.GetEffectingButton() == EKeys::RightMouseButton ? ToggleCamp() : FReply::Handled();
    if (bBagOpen)
    {
        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton)
        {
            if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
            return PressedEntry ? CancelEntry() : ToggleBag();
        }
        return FReply::Handled();
    }
    if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton && CanAttackWithPointer())
    {
        if (!IsMouseLook())
        {
            LastPoint = Mouse.GetScreenSpacePosition();
            if (!IsWorldPoint(LastPoint)) return FReply::Handled();
        }
        if (Melee.PendingRelease()) UpdateMelee();
        if (Melee.HasRequest() || Walker->Health() <= 0 || Walker->GetTraversal() != EGHTraversal::None)
            return FReply::Handled();
        if (Walker->HeldItem() == EGHHeldItem::Firearm)
        {
            Walker->Hands().UseFirearm(BowAim());
            return FReply::Handled();
        }
        if (Walker->HeldItem() == EGHHeldItem::Bow)
        {
            if (bBowHeld || QueuedBow) return FReply::Handled();
            auto& Hands = Walker->Hands();
            if (Hands.BowCooldown() > 0.)
                QueuedBow = FQueuedBow{Walker->Actions().Life(),Walker->Mount().SeatRevision(),IsMouseLook(),{}};
            else if (Hands.BeginBow(BowAim()))
                BowSound(EBowSound::Draw);
            else return FReply::Handled();
            bBowHeld = true;
            if (!IsMouseLook())
            {
                // 自由光标拉弓只捕获松键和拖动，保持镜头不动。
                return CapturePress();
            }
            return FReply::Handled();
        }
        if (Melee.IsHeld() || GuardLife || Walker->Actions().Current() == EGHMotion::Guard ||
            !Walker->IsLocallyControlled() || Walker->Mount().IsMounted()) return FReply::Handled();
        MeleeNoticeUntil = 0.;
        auto* Journal = Player->FindComponentByClass<UGHJourney>();
        // 剑击由专服在挥剑时找目标，只有空手在按下时绑定一只兽。
        AGHBeast* Target = nullptr;
        if (Journal && Walker->HeldItem() != EGHHeldItem::Sword)
        {
            const auto* Camp = Journal->State().Camp.Get();
            // 锁定距离大于可攻击距离，够不到时照常空挥。
            Target = LockedTarget.Get();
            if (!LockedEncounter)
                Target = GH::Melee::SelectTarget(*Walker.Get(), IsValid(Camp) ? Camp->Beast.Get() : nullptr);
            else if (Target && (Target->Encounter() != LockedEncounter || !Target->Health() || !Target->CanReach(*Walker.Get())))
                Target = nullptr;
        }
        Melee.Press([Journal, Target] { return Journal ? Journal->Send(EGHAction::Charge, 0, Target) : 0; });
        return FReply::Handled();
    }
    if (bWalking && Walker.IsValid() && !Walker->Actions().Allows(EGHMotion::Tool) &&
        Mouse.GetEffectingButton() == EKeys::LeftMouseButton) return FReply::Handled();
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton)
    {
        // 钻机作业只由左键控制，右键不打断连续作业。
        if (bDrillHeld) return FReply::Handled();
        if (StrokeStart || PointerState.IsPressed()) return FReply::Handled();
        if (HasTerrainTool() && !IsMouseLook())
        {
            // 自由指针下右键只临时转动镜头，松开仍在原指针位置操作。
            PointerState.Orbit();
            LastPoint = Mouse.GetScreenSpacePosition();
            return SetViewCapture(true);
        }
        auto Reply = IsMouseLook() ? FReply::Handled() : MouseLook(true);
        if (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Sword && !bBuilding)
            SetSwordGuard(true);
        else if (CameraDistance <= 850 && HasAimWeapon())
            SetAim(!bAiming || !Preferences->On(Setting::AimToggle));
        return Reply;
    }
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill)
    {
        const bool bLook = IsMouseLook();
        if (!bLook) PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
        auto Reply = bLook ? FReply::Handled() : CapturePress();
        bDrillHeld = true;
        AimBrush(AimPoint(),false);
        SubmitBrush();
        return Reply;
    }
    if (bWalking && bBuilding && (ActionMode == EGHBuildAction::Place || ActionMode == EGHBuildAction::Block ||
        ActionMode == EGHBuildAction::Shorten || ActionMode == EGHBuildAction::Dismantle))
    {
        if (StrokeStart || Placements.Pending() || (!IsMouseLook() && !IsWorldPoint(Mouse.GetScreenSpacePosition())))
            return FReply::Handled();
        const bool bLook = IsMouseLook();
        PressPoint = LastPoint = bLook ? AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
        if (Construction.Frozen) return ConfirmStock();
        if (ActionMode == EGHBuildAction::Place && Placement.Pattern == EGHBuildPattern::Span)
            return PickSpan(PressPoint);
        FGHBuildRequest Start;
        const auto Shown = BuildPreview;
        const auto ShownAt = PreviewPoint;
        AimBrush(PressPoint, false, &Start);
        if (!Start.Aim.IsNormalized()) return FReply::Handled();
        if (Shown && ShownAt.Equals(PressPoint,1.) &&
            !GH::Building::FPlacementSequence::SamePlacement(*Shown, Start)) return FReply::Handled();
        if (ActionMode == EGHBuildAction::Shorten || ActionMode == EGHBuildAction::Dismantle)
        {
            if (!BuildPreview) return FReply::Handled();
            Construction.Frozen = Start;
            Construction.LengthCm = Start.LengthCm;
            return MouseLook(false);
        }
        StrokeStart = Start;
        return bLook ? FReply::Handled() : CapturePress();
    }
    if (bWalking && (bBuilding || IsShooting()))
    {
        if (!IsMouseLook()) LastPoint = Mouse.GetScreenSpacePosition();
        AimBrush(AimPoint(), true);
        return FReply::Handled();
    }
    if (IsMouseLook())
    {
        AimBrush(AimPoint(), true);
        return FReply::Handled();
    }
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 按下时锁定已经显示的目标。快速移动再按下时，先补算最新鼠标点。
    if (bWalking && (!BrushHit || !BrushHit->Pointer.Equals(PressPoint,.25))) AimBrush(PressPoint,false);
    return CapturePress();
}

FReply SGHPlanetView::PointerUp(const FPointerEvent& Mouse)
{
    if (CameraDrag) return EndCameraDrag(Mouse);
    // 转镜期间忽略了左键按下，松开左键也不能释放右键的捕获。
    if (PointerState.IsOrbiting() && Mouse.GetEffectingButton() == EKeys::LeftMouseButton) return FReply::Handled();
    if (bDrillHeld && Mouse.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        bDrillHeld = false;
        if (!PointerState.IsPressed()) return FReply::Handled();
        PointerState.Reset();
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (BlueprintActive() && !PointerState.IsOrbiting()) return Blueprints->Release(Mouse);
    if (Mouse.GetEffectingButton() == EKeys::RightMouseButton && GuardLife)
    {
        SetSwordGuard(false);
        return FReply::Handled();
    }
    if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton && bBowHeld)
    {
        const bool bLook = IsMouseLook();
        if (!bLook) LastPoint = Mouse.GetScreenSpacePosition();
        bBowHeld = false;
        if (HasAimWeapon() && HasMouseCapture() && (bLook || IsWorldPoint(LastPoint)))
        {
            if (QueuedBow) QueuedBow->ReleasedAim = BowAim();
            else ReleaseArrow(BowAim());
        }
        else CancelBowInput();
        PointerState.Reset();
        if (Construction.Frozen) return MouseLook(false);
        return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
    }
    if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton && Melee.Release())
    {
        // 等同批 Ctrl、滑铲和疾步输入到齐，在发包前处理松键。只等 Slate 的绘制更新会在低帧时多蓄一帧。
        if (Melee.PendingRelease() && !ReleaseTick.IsValid())
        {
            ReleaseTick = FWorldDelegates::OnWorldTickStart.AddSPLambda(this,
                [this](UWorld* World, ELevelTick, float)
                {
                    if (Walker.IsValid() && Walker->GetWorld() != World) return;
                    FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
                    ReleaseTick.Reset();
                    if (Melee.PendingRelease()) UpdateMelee();
                });
        }
        return FReply::Handled();
    }
    if (bCampOpen) return FReply::Handled();
    if (bBagOpen)
    {
        if (PressedEntry && Mouse.GetEffectingButton() == EKeys::LeftMouseButton)
            return DropEntry(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton)
    {
        if (PointerState.IsOrbiting())
        {
            PointerState.Reset();
            auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
            if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
            return Reply;
        }
        if (!Preferences->On(Setting::AimToggle)) SetAim(false);
        return FReply::Handled();
    }
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (StrokeStart)
    {
        const bool bLook = IsMouseLook();
        const auto Shown = BuildPreview;
        const FVector2D End = bLook ? LastPoint : FVector2D(Mouse.GetScreenSpacePosition());
        AimBrush(End, false);
        if (HasMouseCapture() && Walker.IsValid() && BuildPreview)
        {
            if (BuildPreview->Action == EGHBuildAction::Place ||
                BuildPreview->Action == EGHBuildAction::Block)
            {
                // 不把松开一帧的跳变、迟到的库存、他人抢占后的新位置当成玩家同意。
                if (Shown && GH::Building::FPlacementSequence::SamePlacement(*Shown, *BuildPreview))
                {
                    if (BuildPreview->Pattern == EGHBuildPattern::Volume)
                    {
                        Construction.Frozen = *BuildPreview;
                        UnlockPlacement();
                    }
                    else SubmitPlacement(*BuildPreview);
                }
                else BrushHint = GH::Building::BuildText::Reason(GH::Building::EPlacement::Stale);
            }
            else Walker->SubmitBuild(*BuildPreview);
        }
        StrokeStart.Reset();
        ClearBuildPreview();
        PointerState.Reset();
        if (Construction.Frozen) return MouseLook(false);
        return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
    }
    if (IsMouseLook()) return FReply::Handled();
    if (bWalking && !bBuilding && HasMouseCapture() &&
        PointerState.CanClick((Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared()))
    {
        SubmitBrush();
    }
    PointerState.Reset();
    return FReply::Handled().ReleaseMouseCapture();
}

void SGHPlanetView::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    // 开包和格子拖放也会归还鼠标捕获，不代表角色丢失了键盘焦点。
    if (!bBagOpen && LockedEncounter) SetCombatTarget(nullptr);
    CancelAttacks(bBagOpen ? GH::Planet::EInputLoss::BagCapture : GH::Planet::EInputLoss::WorldCapture);
    if (bBagOpen)
    {
        if (PressedEntry)
        {
            ResetEntryDrag();
            ClearBuildPreview();
            ClearBrush();
        }
        return;
    }
    // 正常转镜结束时已在 EndCameraDrag 清理手势，保留当前预览和准入结果。
    if (BuildPin != EBuildPin::None && !CameraDrag && !StrokeStart && !(BlueprintActive() && Blueprints->Held()) &&
        !PointerState.IsPressed() && HasKeyboardFocus()) return;
    if (!HasTerrainTool() || !HasKeyboardFocus()) ClearBrush();
    ResetPointerInput();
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
    if (bCampOpen) return FReply::Unhandled();
    if (bBagOpen)
    {
        if (!PressedEntry) return FReply::Unhandled();
        UpdateEntryDrag(Mouse.GetScreenSpacePosition());
        // 每帧只在 Tick 计算最后一次移动的预览，避免高回报率鼠标重复求解同一片积木。
        return FReply::Handled();
    }
    if (StrokeStart || (BlueprintActive() && Blueprints->Held()))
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
    if (BuildPin == EBuildPin::Camera && !FVector2D(Mouse.GetCursorDelta()).IsNearlyZero() &&
        (IsMouseLook() || LastPoint.IntPoint() != FVector2D(Mouse.GetScreenSpacePosition()).IntPoint()))
        UnlockPlacement();
    if ((IsMouseLook() || PointerState.IsOrbiting()) && Walker.IsValid())
    {
        RotateView(Mouse.GetCursorDelta());
        return FReply::Handled();
    }
    if (PointerState.IsPressed() && (bBuilding || (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Bow)))
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (!HasMouseCapture())
    {
        // Slate 在释放捕获后会合成悬停。没有实际位移时沿用准星或临时转镜前的光标位置。
        if ((HasTerrainTool() || bBuilding || BlueprintActive()) && FVector2D(Mouse.GetCursorDelta()).IsNearlyZero())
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
    if (BuildRotation)
    {
        const int32 Degrees = Mouse.IsShiftDown() ? 1 : 15;
        if (Mouse.GetWheelDelta()) RotateBuild(Mouse.GetWheelDelta() > 0 ? Degrees : -Degrees);
        return FReply::Handled();
    }
    if (UsingBuildView())
    {
        if (StrokeStart || (BlueprintActive() && Blueprints->Held())) return FReply::Handled();
        if (CameraDrag) CameraDrag->bMoved = true;
        if (!IsBuildFlying()) PinBuildCamera();
        return ZoomCamera(Mouse.GetWheelDelta());
    }
    if (bPulling) return ZoomCamera(Mouse.GetWheelDelta());
    const auto Wheel=Mouse.GetWheelDelta()>0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
    if (!bBagOpen && !bCampOpen && Preferences->Resolve(Wheel,Mouse.GetModifierKeys()).IsValid())
    {
        auto Reply=Dispatch(Wheel,Mouse,true,&Mouse);
        Dispatch(Wheel,Mouse,false,&Mouse);
        return Reply;
    }
    if (BlueprintActive() || bCampOpen) return FReply::Handled();
    if (bBagOpen)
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
                AimBrush(AimPoint(),false);
            }
            return FReply::Handled();
        }
        if (bAiming || StrokeStart || (PointerState.IsPressed() && HasTerrainTool())) return FReply::Handled();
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
        if (!Event.IsRepeat() && !StrokeStart && Walker->GetTraversal() == EGHTraversal::None && !Walker->Mount().IsMounted())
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
            else if (Construction.Focus) BuildPin = EBuildPin::Manual;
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
    if (bBuilding && !bBagOpen && !bCampOpen && Key == EKeys::Escape)
        return Event.IsRepeat() ? FReply::Handled() : CancelConstruction();
    if (Construction.Frozen && bBuilding && !bBagOpen && !bCampOpen && Key == EKeys::Enter)
        return Event.IsRepeat() ? FReply::Handled() : ConfirmStock();
    // 优先释放环视或临时转镜，避免同一次 Esc 又返回组合上级或打开菜单。
    if (Key == EKeys::Escape && (IsMouseLook() || PointerState.IsOrbiting()))
        return Event.IsRepeat() ? FReply::Handled() : MouseLook(false);
    if (BlueprintActive())
    {
        if (!Blueprints->Typing() && (Key == EKeys::Tab || Key == EKeys::I || Key == EKeys::J) && !Event.IsRepeat())
        {
            Blueprints->Close();
            return Key == EKeys::J ? ToggleCamp() : ToggleBag();
        }
        FReply Reply = Blueprints->Key(Event);
        if (Reply.IsEventHandled()) return Reply;
    }
    if (bBuilding && !bBagOpen && !bCampOpen && Key == EKeys::Z)
    {
        if (!Event.IsRepeat()) Placement.bOverride = true;
        return FReply::Handled();
    }
    if (bWalking && (Key == EKeys::LeftAlt || Key == EKeys::RightAlt) && !Event.IsRepeat() &&
        (bBuilding && !bBagOpen && ActionMode == EGHBuildAction::Place))
        return AlignBuild(GH::Building::EAlignmentCommand::Auto);
    // 移动键在背包和拖放期间仍交给角色，Ctrl 留给物品拆分。
    if (bWalking && Walker.IsValid())
    {
        if (!bCampOpen && HandleMovementKey(Event)) return FReply::Handled();
        if (bNetworkPlayer && Key == EKeys::L && !Event.IsRepeat())
        {
            if (!Melee.QueueDash()) Walker->Actions().Input(EGHMotion::Dash);
            return FReply::Handled();
        }
    }
    if (PressedEntry)
    {
        if (Key == EKeys::Escape || Key == EKeys::Tab || Key == EKeys::I)
            return CancelEntry();
        return FReply::Handled();
    }
    if (bNetworkPlayer && bWalking && !bBagOpen && !Event.IsRepeat())
    {
        if (Key == EKeys::F9 && !bCampOpen && !bBuilding && Walker.IsValid())
        {
            if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>()) NotifyMelee(FX->CycleComfort());
            return FReply::Handled();
        }
        if (Key == EKeys::J || (bCampOpen && Key == EKeys::Escape)) return ToggleCamp();
        if (!bCampOpen && Walker.IsValid() && (Key == EKeys::K || Key == EKeys::U))
        {
            return UseEntry(Key == EKeys::K ? GH::Pack::EEntry::Sword : GH::Pack::EEntry::Bow);
        }
        if (Key == EKeys::H && Walker.IsValid())
        {
            if (auto* Journey = Player->FindComponentByClass<UGHJourney>())
                Journey->Send(Walker->Mount().IsMounted() ? EGHAction::Dismount : EGHAction::Mount);
            return FReply::Handled();
        }
    }
    // 营地面板打开时也允许躲避反击。
    if (bCampOpen && Key != EKeys::LeftControl && Key != EKeys::RightControl) return FReply::Handled();
    if (bBagOpen && Key == EKeys::Escape)
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
    if (bWalking && !bBagOpen && Key == EKeys::F && !Event.IsRepeat())
    {
        if (auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>())
            if (auto* Item = Bag->NearestItem())
            {
                const int32 Request = Walker->Hands().BowRequest();
                CancelBowInput();
                Bag->ServerPickUp(Item,Request);
            }
        return FReply::Handled();
    }
    if (bWalking && !bBagOpen && Key == EKeys::Q && !Event.IsRepeat() && CycleCombatTarget())
        return FReply::Handled();
    if (bWalking && !bBagOpen && Key == EKeys::E && !Event.IsRepeat())
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Bag && Bag->CanAccessChest())
            return ToggleBag(GH::Pack::EPage::Chest);
    }
    if (bWalking && (Key == EKeys::I || Key == EKeys::Tab || (bBagOpen && Key == EKeys::Escape)))
        return Event.IsRepeat() ? FReply::Handled() : ToggleBag();
    // 浏览背包时仍使用同一套快捷栏绑定。拖动、弹窗等独占输入由各自的入口拦截。
    if (bNetworkPlayer && bWalking && Hotbar)
    {
        static const FKey Digits[] = {EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,
            EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero};
        static_assert(UE_ARRAY_COUNT(Digits) == GH::Pack::FHotbar::Count);
        const int32 Slot = MakeArrayView(Digits).IndexOfByKey(Key);
        if (Slot != INDEX_NONE) return Event.IsRepeat() ? FReply::Handled() : UseHotbar(Slot);
    }
    if (bBagOpen)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        if (!bNetworkPlayer) return FReply::Handled();
        using GH::Pack::EEntry;
        if (Key == EKeys::X && Walker.IsValid())
        {
            Walker->Equip(EGHHeldItem::Empty);
            return FReply::Handled();
        }
        if (Key == EKeys::K) return UseEntry(EEntry::Sword);
        if (Key == EKeys::U) return UseEntry(EEntry::Bow);
        if (Key == EKeys::T) return UseEntry(EEntry::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        return FReply::Handled();
    }
    if (Key == EKeys::Escape)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        if (LockedEncounter)
        {
            SetCombatTarget(nullptr);
            return FReply::Handled();
        }
        if (StrokeStart) return MouseLook(IsMouseLook());
        bMenuLook=IsMouseLook();
        bInitialCursor=Preferences->On(Setting::Cursor);
        ClearWalkInput();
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
    if (!bBuilding && Key == EKeys::X && !Event.IsRepeat())
    {
        Walker->Equip(EGHHeldItem::Empty);
        ClearBrush();
        PendingShot = 0;
        return MouseLook(IsMouseLook());
    }
    if (Key == EKeys::R && !bBuilding && Walker->HeldItem() == EGHHeldItem::Firearm && !Event.IsRepeat())
    {
        Walker->Hands().UseFirearm(FVector::ForwardVector,true);
        return FReply::Handled();
    }
    if (Key == EKeys::R && !bBuilding && Walker->HeldItem() == EGHHeldItem::Bow && !Event.IsRepeat())
    {
        if (Walker->Hands().DrawingBow())
            Walker->Hands().NotifyBow(INVTEXT("拉弓时无法制箭"));
        else if (auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>())
            Bag->ServerMakeArrows(Bag->GetSnapshot().Revision);
        return FReply::Handled();
    }
    if (Key == EKeys::R && IsShooting() && !Event.IsRepeat())
    {
        bShell = !bShell;
        ClearBuildPreview();
        PointerState.CancelClick();
        return FReply::Handled();
    }
    if (bBuilding && !Event.IsRepeat())
    {
        if (Key == EKeys::T) return SelectAction(EGHBuildAction::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (ActionMode == EGHBuildAction::Winch)
        {
            if (Key == EKeys::R) return ControlWinch(EGHBuildAction::Reel);
            if (Key == EKeys::X) return ControlWinch(EGHBuildAction::Release);
        }
        if (Key == EKeys::R && ActionMode == EGHBuildAction::StrikeJoint) return NextJoint();
    }
    if (Key == EKeys::LeftControl || Key == EKeys::RightControl)
    {
        if (bBuilding) return FReply::Handled();
        if (!Event.IsRepeat() && !StrokeStart && (!PointerState.IsPressed() || bBowHeld) && Walker->GetTraversal() == EGHTraversal::None &&
            Walker->GetCharacterMovement()->IsMovingOnGround() && !Walker->bIsCrouched)
        {
            if (Melee.HasRequest() && Walker->RollCooldown() > 0.f)
                NotifyMelee(INVTEXT("翻滚冷却中，仍可松手出招"));
            else
            {
                SetAim(false);
                Walker->Actions().Input(EGHMotion::Roll);
                if (Melee.HasRequest() && !Walker->HasPendingRoll() && !Walker->Actions().HasBuffer())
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
        Placement.bOverride = false;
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

void SGHPlanetView::ClearWalkInput(bool bKeepBuildCamera)
{
    // 切到 F10 调参时保留已脱离角色的机位，停止未完成的推拉和平移。
    ResetBuildView(bKeepBuildCamera && UsingBuildView());
    BuildCamera.PendingMove = BuildCamera.ZoomTravel = FVector::ZeroVector;
    Placement.bOverride = false;
    if (Blueprints) Blueprints->HoldFree(false);
    SurfacePoint.Reset();
    ResetPointerInput();
    if (LockedEncounter) SetCombatTarget(nullptr);
    CancelAttacks(GH::Planet::EInputLoss::Focus);
    if (Walker.IsValid()) Walker->Actions().ClearBuffer();
    if (PressedEntry) ResetEntryDrag();
    ClearBrush();
    InputBindings.Reset();
    StopWalkInput();
}

void SGHPlanetView::StopWalkInput()
{
    HeldKeys.Reset();
    bRunLocked=bSprintLocked=false;
    LastForward=-1.;
    if (Walker.IsValid())
    {
        Walker->StopJumping();
        Walker->RequestRoll(false);
        Walker->SetSprinting(false);
    }
}

void SGHPlanetView::OnFocusLost(const FFocusEvent& Event)
{
    ClearWalkInput(true);
    if (HasMouseCapture())
    {
        FWidgetPath Path;
        auto& Slate = FSlateApplication::Get();
        if (Slate.GeneratePathToWidgetUnchecked(SharedThis(this), Path))
            Slate.ProcessReply(Path, FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock(), nullptr, nullptr);
    }
    SCompoundWidget::OnFocusLost(Event);
}

void SGHPlanetView::CloseScene()
{
    if (Blueprints) Blueprints->Close();
    EndBuildMode();
    ClearWalkInput();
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
        if (State && State->GetHomeScene() == Scene.Get()) State->CloseHome();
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
