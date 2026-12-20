#include "Planet/SGHPlanetView.h"
#include "Planet/GHGunRecoil.h"
#include "Settings/SGHSettingsMenu.h"
#include "Engine/LocalPlayer.h"
#include "Widgets/SOverlay.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHMeleeContact.h"
#include "Inventory/SGHHotbar.h"
#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHWinch.h"
#include "Building/GHHomeBuilding.h"
#include "Planet/GHPlanetMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/SGHFieldPack.h"
#include "Combat/GHTrainingBeast.h"
#include "Planet/GHWildBeast.h"
#include "Journey/GHJourney.h"
#include "Planet/GHFallenRock.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Layout/WidgetPath.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Debug/GHDebug.h"
#include "Settings/GHRuleDefaults.h"
#include "Debug/Inspect/GHDebugPlacement.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

using Setting = GH::Options::EId;

namespace
{
    using GH::Planet::HomeCenter;
    void BindBuildInput(UGHDebugTuning& Store, EGHParam Id, TAutoConsoleVariable<float>& Variable)
    {
        // 控制台只提供显式的本机覆盖。保留声明的 double 精度，避免把 0.28f 误判成用户修改。
        const auto Refresh = [&Store, Id](IConsoleVariable* CVar)
        {
            const auto& Def = GH::Debug::Def(Id);
            const double Initial = Def.Setting.GetValue();
            const float Value = CVar->GetFloat();
            const double Local = !FMath::IsFinite(Value) || Value == float(Initial)
                ? Initial : FMath::Clamp(double(Value), Def.Min, Def.Max);
            Store.SetBaseline(Id, Store.Configured(Id, Local));
        };
        auto& Changed = Variable->OnChangedDelegate();
        if (!Changed.IsBoundToObject(&Store)) Changed.AddWeakLambda(&Store, Refresh);
        Refresh(Variable.AsVariable());
    }
    constexpr double MaxZoomMeters = 60000;

    // 仅影响本地发起下一笔施工的节奏。权威范围和高度使用家园下发的配置。
    TAutoConsoleVariable<float> BuildRepeatSeconds(TEXT("gh.Build.RepeatSeconds"), float(GH::Defaults::BuildRepeat),
        TEXT("连续放置最小间隔（秒）"));
    TAutoConsoleVariable<float> BuildReplySeconds(TEXT("gh.Build.ReplySeconds"), float(GH::Defaults::BuildReply),
        TEXT("超时后停止连续施工并释放输入（秒）"));
    TAutoConsoleVariable<float> BuildMovePixels(TEXT("gh.Build.MovePixels"), float(GH::Defaults::BuildPixels),
        TEXT("自由光标连放最小移动量（像素）"));
    TAutoConsoleVariable<float> BuildGroundMoveCm(TEXT("gh.Build.GroundMoveCm"), float(GH::Defaults::BuildGround),
        TEXT("地基连放最小命中点间距（厘米）"));
}

void SGHPlanetView::Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home)
{
    Player = Controller;
    Preferences = Controller->GetLocalPlayer()->GetSubsystem<UGHPlayerSettings>();
    // 切出游戏窗口时 Slate 可能保留控件焦点，切回后不能沿用未收到松键的输入。
    if (const auto* Viewport = Controller->GetWorld()->GetGameViewport())
        if (auto Window = Viewport->GetWindow())
            Window->GetOnWindowDeactivatedEvent().AddSP(this, &SGHPlanetView::ClearWalkInput);
    if (auto* Store = Controller->GetWorld()->GetSubsystem<UGHDebugTuning>())
    {
        BindBuildInput(*Store, EGHParam::BuildRepeat, BuildRepeatSeconds);
        BindBuildInput(*Store, EGHParam::BuildReply, BuildReplySeconds);
        BindBuildInput(*Store, EGHParam::BuildPixels, BuildMovePixels);
        BindBuildInput(*Store, EGHParam::BuildGround, BuildGroundMoveCm);
    }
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
        return IsMouseLook() || bToolOrbit ? EMouseCursor::None : EMouseCursor::Default;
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
        Hotbar->Refresh(ActiveEntry());
    UpdateCombatFocus();
    if (bAiming && (!IsMouseLook() || !HasAimWeapon())) SetAim(false);
    if (MeleeId) UpdateMelee();
    BowTarget.Reset();
    bOutsideBowSeat = false;
    if (bBowHeld && (!HasAimWeapon() || (!QueuedBow && !Walker->Hands().DrawingBow()) || !HasMouseCapture()))
        CancelBowInput();
    if (QueuedBow) UpdateQueuedBow();
    // 联机接管角色时，延迟到达的视角切换可能把本地相机换回角色。
    if (bNetworkPlayer && Camera.IsValid() && Player.IsValid() && Player->GetViewTarget() != Camera.Get())
        Player->SetViewTarget(Camera.Get());
    if (bNetworkPlayer && Camera.IsValid())
        Buildings.UpdateWinches(*Camera.Get(), TerrainMaterial.Get());
    if (Walker.IsValid())
    {
        Suit.UpdateShadow(*Walker.Get());
        using GH::Pack::EEntry;
        const bool bDragMaterial = PressedEntry && *PressedEntry != EEntry::Soil &&
            GH::Pack::Draggable(*PressedEntry);
        const bool bPlaceMode = ActionMode == EGHBuildAction::Place ||
            (ActionMode == EGHBuildAction::Block && BlockTool <= GH::Building::Block::ETool::Fill);
        Walker->Hands().PreviewCarry(bWalking && !bCampOpen && (bPulling ? bDragMaterial : bBuilding && bPlaceMode));
        if (bWalking)
        {
            // 拖动施工期间固定透视投影，两条射线共用按下时的视点。
            if (bDrillHeld && (!HasMouseCapture() || !HasKeyboardFocus() || bBuilding ||
                Walker->HeldItem() != EGHHeldItem::Drill || Walker->GetTraversal() != EGHTraversal::None))
                bDrillHeld = false;
            const bool bHoldingBrush = bPressed && !bDrillHeld && !bBuilding && !bDragging && BrushHit.IsSet();
            if (!StrokeStart && !bHoldingBrush) FollowCharacter(DeltaSeconds);
            // 相机更新后只采样一次，瞄准同步、准星和目标标签共享结果。按下和松开仍即时采样。
            if (GH::Planet::IsRanged(Walker->HeldItem()) && ((IsMouseLook() && !bBuilding) || HasFreeAimPoint()))
            {
                AGHBeast* Target = nullptr;
                FVector Point = FVector::ZeroVector;
                const FVector Direction = BowAim(&Target, &Point);
                const auto& Seat = Walker->Mount();
                bOutsideBowSeat = Seat.IsMounted() && !Seat.AllowsBow(Direction);
                if (!bOutsideBowSeat) BowTarget = Target;
                if (Walker->HeldItem() == EGHHeldItem::Firearm)
                    Walker->Hands().AimFirearm(bAiming ? Direction : FVector::ZeroVector);
                else Walker->Hands().PreviewBow(Direction, float(AimAlpha), Point);
                if (bBowHeld) Walker->Hands().AimBow(Direction);
            }
            RangedFlash = FMath::Max(0.f, RangedFlash - DeltaSeconds);
            if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>())
            {
                FX->AllowCamera(IsMouseLook() && !bAiming && !bBuilding && !bBowHeld && HasKeyboardFocus());
                // 箭可能在换枪后才命中，以服务端回执区分来源，锁定本次提示的时长。
                const bool bArrowHit = FX->TakeArrow();
                const bool bFirearmHit = FX->TakeFirearm();
                if (bArrowHit) BowSound(EBowSound::Hit);
                if (bArrowHit || bFirearmHit)
                {
                    const auto Id = bFirearmHit ? EGHParam::FirearmHitMs : EGHParam::BowHitMs;
                    RangedFlash = RangedFlashDuration = float(GH::Debug::Read(Walker->GetWorld(),Id) * .001);
                }
                if (FX->TakeTooFar()) NotifyMelee(INVTEXT("靠近后出招"));
            }
            HitFlash = FMath::Max(0.f, HitFlash - DeltaSeconds);
            const auto& Reply = Walker->GetBuildReply();
            if (PendingPlacement)
            {
                const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
                if (Reply.Operation >= PendingPlacement && (Reply.Operation != PendingPlacement ||
                    Reply.Result != GH::Building::EPlacement::Ready ||
                    (State && State->GetBuildRevision() >= Reply.Revision)))
                    PendingPlacement = 0;
                else if (FPlatformTime::Seconds() >= PlacementDeadline)
                    PendingPlacement = HeldPlacement = 0;
            }
            if (PendingShot && Reply.Operation >= PendingShot)
            {
                if (Reply.Operation == PendingShot && Reply.Action == EGHBuildAction::Block &&
                    Reply.Result == GH::Building::EPlacement::Ready && !Reply.bReplay)
                    HitFlash = .16f;
                PendingShot = 0;
            }
            if (Menu->Active()) return;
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
                if (HeldPlacement) ContinuePlacement();
            }
            else
            {
                if (bTraversing) SetAim(false);
                HeldPlacement = 0;
                StrokeStart.Reset();
                ClearBuildPreview();
                ClearBrush();
            }
            if (bTraversing) return;
            const auto Held = [this](FKey Key, FKey Arrow) { return HeldKeys.Contains(Key) || HeldKeys.Contains(Arrow); };
            const double Forward = (bRunLocked || Held(EKeys::W,EKeys::Up)) - Held(EKeys::S,EKeys::Down);
            const double Right = Held(EKeys::D,EKeys::Right) - Held(EKeys::A,EKeys::Left);
            const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
            const double Vertical = Walker->GetCharacterMovement()->IsFlying() ?
                HeldKeys.Contains(EKeys::SpaceBar) - HeldKeys.Contains(EKeys::C) : 0.;
            const FVector Facing = CombatForward();
            Walker->AddMovementInput((Facing * Forward + Up.Cross(Facing) * Right + Up * Vertical).GetSafeNormal());
            return;
        }
    }
    const auto Size = Geometry.GetLocalSize();
    const double NewAspect = Size.X / FMath::Max(1.0, double(Size.Y));
    if (NewAspect != Aspect)
    {
        Aspect = NewAspect;
        UpdateCamera();
    }
    if (Camera.IsValid() || !Scene.IsValid() || !Scene->IsReady() || !Player.IsValid()) return;
    if (bNetworkPlayer)
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(Player->GetPawn());
        if (!Pawn || !Pawn->IsLocallyControlled()) return;
    }
    auto* Material = TerrainMaterial.Get();
    if (!Material) return;

    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    auto* Actor = Player->GetWorld()->SpawnActor<ACameraActor>(Spawn);
    if (!Actor) return;
    Camera = Actor;
    auto* Lens = Actor->GetCameraComponent();
    Lens->SetConstraintAspectRatio(false);
    auto& Post = Lens->PostProcessSettings;
    Post.bOverride_AutoExposureMethod = true;
    Post.AutoExposureMethod = AEM_Manual;
    Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Post.AutoExposureApplyPhysicalCameraExposure = false;
    Post.bOverride_AutoExposureBias = true;
    Post.AutoExposureBias = 0;
    Post.bOverride_MotionBlurAmount = true;
    Post.MotionBlurAmount = 0;
    UpdateCamera();

    auto* Sky = NewObject<UDynamicMeshComponent>(Actor);
    Sky->SetupAttachment(Actor->GetRootComponent());
    Sky->SetAbsolute(false, true, true);
    // 星空跟随镜头平移，穹顶要在最远视距的星球背后。
    Sky->SetWorldScale3D(FVector(16));
    Sky->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
    Sky->SetMaterial(0, Material);
    Sky->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Sky->SetCastShadow(false);
    Sky->SetMesh(GH::Planet::BuildSky());
    Sky->RegisterComponent();
    PreviousView = Player->GetViewTarget();
    Player->SetViewTarget(Actor);
    if (bAutoLand)
    {
        // 自动降落也要应用按钮回复里的焦点和相对鼠标捕获。
        auto& Slate = FSlateApplication::Get();
        const FReply Reply = ToggleLanding();
        FWidgetPath Path;
        if (bWalking && Slate.GeneratePathToWidgetUnchecked(SharedThis(this),Path))
            Slate.ProcessReply(Path,Reply,nullptr,nullptr);
    }
}

void SGHPlanetView::UpdateCamera()
{
    if (!Camera.IsValid()) return;
    if (bWalking)
    {
        FollowCharacter();
        return;
    }
    const FVector Direction = FRotator(Pitch, Yaw, 0).Vector();
    double Distance = Terrain->Radius() + Terrain->SurfaceHeight(Direction) + Altitude;
    FHitResult Hit;
    if (Camera->GetWorld()->LineTraceSingleByChannel(Hit,
        HomeCenter + Direction * 50000, HomeCenter, ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(HomeOrbit), true, Walker.Get())))
    {
        Distance = FMath::Max(Distance, FVector::Dist(HomeCenter, Hit.ImpactPoint) * .01 + 4);
    }
    // 接近地表时逐渐抬起视线，沿切平面看向前方山脊。
    FRotator Look(-Pitch, Yaw + 180, 0);
    Look.Pitch += 76 * (1 - FMath::SmoothStep(4.0, 38.0, Altitude));
    Camera->SetActorLocationAndRotation(HomeCenter + Direction * (Distance * 100), Look);
    const double Fov = 2 * FMath::Atan(.435 * FMath::Max(1.0, Aspect));
    Camera->GetCameraComponent()->SetFieldOfView(float(FMath::RadiansToDegrees(Fov)));
}

bool SGHPlanetView::HasTerrainTool() const
{
    return bWalking && !bBuilding && Walker.IsValid() && GH::Planet::TerrainTool(Walker->HeldItem()).IsSet();
}

FVector2D SGHPlanetView::AimPoint() const
{
    const auto& Geo = GetCachedGeometry();
    if (!IsMouseLook() || StrokeStart) return LastPoint;
    // 弓和枪的绘制、预览和发射共用偏上的准星，其他工具仍走视口中心。
    const bool bRanged = Walker.IsValid() && GH::Planet::IsRanged(Walker->HeldItem());
    const FVector2f Anchor(.5f,bRanged ? BowReticleY : .5f);
    return FVector2D(Geo.LocalToAbsolute(FVector2f(Geo.GetLocalSize()) * Anchor));
}

bool SGHPlanetView::HasAimWeapon() const
{
    if (!Walker.IsValid() || bBuilding || bCampOpen || BlueprintActive()) return false;
    // 只有明确支持过肩瞄准的武器才启用变焦、瞄准灵敏度和射击准星。
    const auto Item = Walker->HeldItem();
    return GH::Planet::IsRanged(Item) || Item == EGHHeldItem::BlockGun;
}

bool SGHPlanetView::IsWorldPoint(FVector2D Position) const
{
    const auto Bar = NavigationBar.Pin();
    return GetTickSpaceGeometry().IsUnderLocation(Position) &&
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

void SGHPlanetView::SetAim(bool bEnable)
{
    bAiming = bEnable && HasAimWeapon();
    if (Walker.IsValid())
    {
        // 防御和锁定仍可面向目标侧移，镜头不进入瞄准状态。
        Walker->SetAiming(bAiming || bGuardConfirmed || LockedTarget.IsValid());
        if (!bAiming)
        {
            Walker->Hands().PreviewBow(FVector::ZeroVector, 0.f);
            Walker->Hands().AimFirearm(FVector::ZeroVector);
        }
    }
}

void SGHPlanetView::ResetPointerInput()
{
    bDrillHeld = false;
    SetSwordGuard(false);
    bToolOrbit = false;
    SetAim(false);
    bDragging = bPressed = false;
    HeldPlacement = 0;
    StrokeStart.Reset();
    ClearBuildPreview();
}

FReply SGHPlanetView::MouseLook(bool bEnable)
{
    if (!bEnable || bBuilding || (bBowHeld && bPressed))
    {
        if (LockedEncounter) SetCombatTarget(nullptr);
        CancelMelee();
        CancelBowInput();
    }
    const bool bUnlock = !bEnable && !bBagOpen && (IsMouseLook() || bToolOrbit);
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
    if (!bNetworkPlayer || !bBagOpen || !Walker.IsValid() || !Blueprints || PressedEntry)
        return FReply::Handled();
    ClearWalkInput();
    Walker->Equip(EGHHeldItem::Empty);
    PendingShot = 0;
    bBagOpen = bBuilding = false;
    return Blueprints->Open();
}

FReply SGHPlanetView::ToggleBag(GH::Pack::EPage Page)
{
    if (BlueprintActive()) return FReply::Handled();
    if (!bBagOpen)
    {
        bResumeLook = IsMouseLook();
        ReleasePointerBindings();
        // 只取消尚未松手的操作，已松键的攻击由原动作流程结算。
        if (bMeleeHeld) CancelMelee();
        if (bBowHeld) CancelBowInput();
        ResetPointerInput();
        ClearBrush();
        if (auto Pack = PackWidget.Pin()) Pack->Open(Page);
    }
    else if (auto Pack = PackWidget.Pin()) Pack->ResetDrag();
    BagNotice = FText::GetEmpty();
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

FVector SGHPlanetView::BowAim(AGHBeast** OutHit, FVector* OutPoint) const
{
    FVector Eye, Aim;
    if (!Walker.IsValid() || !Player.IsValid() || !AimRay(AimPoint(), Eye, Aim)) return FVector::ZeroVector;
    return Walker->Hands().SightDirection(Eye, Aim, OutHit, OutPoint);
}

void SGHPlanetView::CancelBowInput()
{
    QueuedBow.Reset();
    bBowHeld = false;
    if (Walker.IsValid()) Walker->Hands().CancelBow();
}

void SGHPlanetView::ReleaseArrow(FVector Direction)
{
    auto& Hands = Walker->Hands();
    if (!Hands.DrawingBow()) return;
    if (Hands.BowDrawWait() > 0.)
    {
        // 已松手的点射仍要完成本次起拉，不能套用到换装后新开的弓上。
        Hands.AimBow(Direction);
        if (!Hands.DrawingBow()) return;
        QueuedBow = FQueuedBow{Walker->Actions().Life(),Walker->Mount().SeatRevision(),UsesLookCamera(),
            Direction,Hands.BowRequest()};
        return;
    }
    Hands.ReleaseBow(Direction);
    if (Hands.BowCooldown() > 0.) BowSound(EBowSound::Release);
}

void SGHPlanetView::UpdateQueuedBow()
{
    // 只保留下一箭。切换装备、上下车、翻滚或失焦后不能补射。
    if (!HasAimWeapon() || Walker->HeldItem() != EGHHeldItem::Bow || Walker->Health() <= 0 ||
        Walker->GetTraversal() != EGHTraversal::None || Walker->Actions().Life() != QueuedBow->Life ||
        Walker->Mount().SeatRevision() != QueuedBow->Seat || UsesLookCamera() != QueuedBow->bLook)
        return CancelBowInput();
    auto& Hands = Walker->Hands();
    if (QueuedBow->Request)
    {
        if (QueuedBow->Request != Hands.BowRequest())
        {
            QueuedBow.Reset();
            return;
        }
        if (Hands.BowDrawWait() > 0.) return;
        const FVector Direction = *QueuedBow->ReleasedAim;
        QueuedBow.Reset();
        ReleaseArrow(Direction);
        return;
    }
    if (Hands.BowCooldown() > 0.) return;
    const auto ReleasedAim = QueuedBow->ReleasedAim;
    QueuedBow.Reset();
    // 点射沿用松手时的方向，仍按住则从冷却结束时起算拉弓时间。
    const FVector Direction = ReleasedAim ? *ReleasedAim : BowAim();
    if (!Hands.BeginBow(Direction)) return CancelBowInput();
    BowSound(EBowSound::Draw);
    if (ReleasedAim) ReleaseArrow(Direction);
}

void SGHPlanetView::CancelMelee()
{
    if (Walker.IsValid()) Walker->Actions().CancelLocalMelee();
    MeleeId = 0;
    bMeleeHeld = bReleaseMelee = bMeleeDash = false;
    MeleeNoticeUntil = 0.;
}

void SGHPlanetView::NotifyMelee(const FText& Notice)
{
    MeleeNotice = Notice;
    MeleeNoticeUntil = FPlatformTime::Seconds() + .001 * GH::Debug::Read(Walker->GetWorld(), EGHParam::MeleeNoticeMs);
}

void SGHPlanetView::UpdateMelee()
{
    if (!Walker.IsValid() || !Player.IsValid() || !UsesLookCamera() || bBuilding ||
        !GH::Planet::CanMelee(Walker->HeldItem()) ||
        !Walker->IsLocallyControlled() || Walker->Health() <= 0)
    {
        CancelMelee();
        return;
    }
    const auto View = Walker->Actions().View();
    if (View.Frame.PressId != MeleeId || View.HeldMs < 0)
    {
        // 切换装备、拒绝或疾步已结束这次按压。保留物理归属直到松键。
        MeleeId = 0;
        bReleaseMelee = bMeleeDash = false;
        return;
    }
    // 同一步先让移动组件处理翻滚、滑铲。等待专服打断原按压，预测移动不能主动取消它。
    if (Walker->GetTraversal() != EGHTraversal::None) return;
    if (Walker->HasPendingRoll() || (SlideInputFrame == GFrameCounter &&
        Walker->GetCharacterMovement()->bWantsToCrouch && !Walker->bIsCrouched)) return;
    if (bMeleeDash)
    {
        bMeleeDash = false;
        Walker->Actions().Input(EGHMotion::Dash);
    }
    // 疾步与松键走同一个可靠通道，疾步被拒时原按压仍能结算。
    if (bReleaseMelee)
    {
        if (auto* Journal = Player->FindComponentByClass<UGHJourney>())
            Journal->Send(EGHAction::ReleaseCharge, MeleeId);
        MeleeId = 0;
        bReleaseMelee = false;
    }
}

FReply SGHPlanetView::OnMouseButtonDoubleClick(const FGeometry& Geo, const FPointerEvent& Mouse)
{
    if (BlueprintActive()) return FReply::Handled();
    if (bBuilding || (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill))
        return OnMouseButtonDown(Geo, Mouse);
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
    const bool bBlueprintOrbit = BlueprintActive() && Blueprints->Aiming() &&
        Mouse.GetEffectingButton() == EKeys::RightMouseButton;
    if (BlueprintActive() && !bBlueprintOrbit) return Blueprints->Press(Mouse);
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
        if (bReleaseMelee) UpdateMelee();
        if (MeleeId || Walker->Health() <= 0 || Walker->GetTraversal() != EGHTraversal::None)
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
                bPressed = true;
                return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
            }
            return FReply::Handled();
        }
        if (bMeleeHeld || GuardLife || Walker->Actions().Current() == EGHMotion::Guard ||
            !Walker->IsLocallyControlled() || Walker->Mount().IsMounted()) return FReply::Handled();
        bMeleeHeld = true;
        MeleeNoticeUntil = 0.;
        auto* Journal = Player->FindComponentByClass<UGHJourney>();
        if (Journal && Walker->HeldItem() == EGHHeldItem::Sword)
        {
            // 锁定只控制出刀朝向。剑击由专服在挥剑时找目标，按下和松开之间不绑定某一只兽。
            MeleeId = Journal->Send(EGHAction::Charge, 0, nullptr);
        }
        else if (Journal)
        {
            const auto* Camp = Journal->State().Camp.Get();
            // 空手沿用单目标。锁定距离大于可攻击距离，够不到时照常空挥。
            AGHBeast* Target = LockedTarget.Get();
            if (!LockedEncounter)
                Target = GH::Melee::SelectTarget(*Walker.Get(), IsValid(Camp) ? Camp->Beast.Get() : nullptr);
            else if (Target && (Target->Encounter() != LockedEncounter || !Target->Health() || !Target->CanReach(*Walker.Get())))
                Target = nullptr;
            MeleeId = Journal->Send(EGHAction::Charge, 0, Target);
        }
        return FReply::Handled();
    }
    if (bWalking && Walker.IsValid() && !Walker->Actions().Allows(EGHMotion::Tool) &&
        Mouse.GetEffectingButton() == EKeys::LeftMouseButton) return FReply::Handled();
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton)
    {
        // 钻机作业只由左键控制，右键不打断连续作业。
        if (bDrillHeld) return FReply::Handled();
        if (bBuilding && StrokeStart) return MouseLook(IsMouseLook());
        if (StrokeStart || bPressed || ((bBuilding || bBlueprintOrbit) && IsMouseLook())) return FReply::Handled();
        if ((bBuilding || bBlueprintOrbit || HasTerrainTool()) && !IsMouseLook())
        {
            // 自由指针下右键只临时转动镜头，松开仍在原指针位置操作。
            bToolOrbit = true;
            LastPoint = Mouse.GetScreenSpacePosition();
            auto Orbit = FReply::Handled().SetUserFocus(SharedThis(this));
            if (FApp::IsUnattended()) return Orbit.CaptureMouse(SharedThis(this));
            return Orbit.UseHighPrecisionMouseMovement(SharedThis(this)).LockMouseToWidget(SharedThis(this));
        }
        auto Reply = IsMouseLook() ? FReply::Handled() : MouseLook(true);
        if (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Sword && !bBuilding && !bBlueprintOrbit)
            SetSwordGuard(true);
        else if (CameraDistance <= 850 && HasAimWeapon())
            SetAim(!bAiming || !Preferences->On(Setting::AimToggle));
        return Reply;
    }
    if (bToolOrbit) return FReply::Handled();
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill)
    {
        const bool bLook = IsMouseLook();
        if (!bLook)
        {
            PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
            bPressed = true;
            bDragging = false;
        }
        bDrillHeld = true;
        AimBrush(AimPoint(),false);
        SubmitBrush();
        if (bLook) return FReply::Handled();
        return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
    }
    if (bWalking && ((IsWallTool() && !IsOpening()) || IsBlockDrag()))
    {
        const bool bLook = IsMouseLook();
        PressPoint = LastPoint = bLook ? AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
        FGHBuildRequest Start;
        AimBrush(PressPoint, false, &Start);
        if (!Start.TargetId) return FReply::Handled();
        StrokeStart = Start;
        if (bLook) return FReply::Handled();
        bPressed = true;
        return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
    }
    if (bWalking && (bBuilding || IsShooting()))
    {
        const bool bLook = IsMouseLook();
        if (!bLook) LastPoint = Mouse.GetScreenSpacePosition();
        AimBrush(AimPoint(), true);
        if (bLook || !HeldPlacement) return FReply::Handled();
        bPressed = true;
        return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
    }
    if (IsMouseLook())
    {
        AimBrush(AimPoint(), true);
        return FReply::Handled();
    }
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 按下时锁定已经显示的目标。快速移动再按下时，先补算最新鼠标点。
    if (bWalking && (!BrushHit || !BrushHit->Pointer.Equals(PressPoint,.25))) AimBrush(PressPoint,false);
    bPressed = true;
    bDragging = false;
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

FReply SGHPlanetView::PointerUp(const FPointerEvent& Mouse)
{
    if (bDrillHeld && Mouse.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        bDrillHeld = false;
        if (!bPressed) return FReply::Handled();
        bPressed = bDragging = false;
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (BlueprintActive() && !bToolOrbit) return FReply::Handled();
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
        bPressed = false;
        return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
    }
    if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton && bMeleeHeld)
    {
        bMeleeHeld = false;
        bReleaseMelee = MeleeId != 0;
        // 等同批 Ctrl、滑铲和疾步输入到齐，在发包前处理松键。只等 Slate 的绘制更新会在低帧时多蓄一帧。
        if (bReleaseMelee && !ReleaseTick.IsValid())
        {
            ReleaseTick = FWorldDelegates::OnWorldTickStart.AddSPLambda(this,
                [this](UWorld* World, ELevelTick, float)
                {
                    if (Walker.IsValid() && Walker->GetWorld() != World) return;
                    FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
                    ReleaseTick.Reset();
                    if (bReleaseMelee) UpdateMelee();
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
        if (bToolOrbit)
        {
            bToolOrbit = false;
            auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
            if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
            return Reply;
        }
        if (!Preferences->On(Setting::AimToggle)) SetAim(false);
        return FReply::Handled();
    }
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    HeldPlacement = 0;
    if (StrokeStart)
    {
        // 释放时重新计算最后一段。快速拖动可能在两帧之间完成，单击则两端重合。
        const bool bLook = IsMouseLook();
        AimBrush(bLook ? LastPoint : FVector2D(Mouse.GetScreenSpacePosition()), false);
        if (HasMouseCapture() && Walker.IsValid() && BuildPreview) Walker->SubmitBuild(*BuildPreview);
        StrokeStart.Reset();
        ClearBuildPreview();
        bPressed = false;
        return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
    }
    if (IsMouseLook()) return FReply::Handled();
    if (bWalking && !bBuilding && bPressed && !bDragging && HasMouseCapture() &&
        (Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared() <= 16)
    {
        SubmitBrush();
    }
    bPressed = false;
    return FReply::Handled().ReleaseMouseCapture();
}

void SGHPlanetView::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    // 开包和格子拖放也会归还鼠标捕获，不代表角色丢失了键盘焦点。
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
    if (LockedEncounter) SetCombatTarget(nullptr);
    if (!QueuedBow || QueuedBow->bLook || !QueuedBow->ReleasedAim) CancelBowInput();
    CancelMelee();
    // 正常解锁、右键转镜结束和单击松开都要保留高亮。失焦由 OnFocusLost 清除。
    if (!HasTerrainTool() || !HasKeyboardFocus()) ClearBrush();
    ResetPointerInput();
}

void SGHPlanetView::RotateView(FVector2D Delta)
{
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    const auto* World = Walker->GetWorld();
    if (Preferences->On(Setting::InvertX)) Delta.X=-Delta.X;
    if (Preferences->On(Setting::InvertY)) Delta.Y=-Delta.Y;
    const double Sensitivity = Preferences->Get(Setting::Sensitivity) *
        (bAiming ? Preferences->Get(Setting::AimSensitivity) : 1.);
    if (!LockedTarget.IsValid())
        Heading = Heading.RotateAngleAxis(FMath::RadiansToDegrees(Delta.X * .006 * Sensitivity), Up);
    // 施工时远处的落点对俯角更敏感，浅俯角放慢微调，近处加快向前推的响应。
    double PitchScale = Preferences->Get(Setting::Vertical);
    if (IsMouseLook() && (bBuilding || HasTerrainTool()) && CurrentDistance <= 850.)
    {
        const double Down = -Elevation;
        const double Fine = FMath::SmoothStep(0.,7.,Down) * (1. - FMath::SmoothStep(10.,21.,Down));
        PitchScale *= 1. - .65*Fine + .35*FMath::SmoothStep(21.,36.,Down);
    }
    Elevation = FMath::Clamp(Elevation - FMath::RadiansToDegrees(Delta.Y * .005 * Sensitivity * PitchScale),
        GH::Debug::Read(World, EGHParam::PitchLow),GH::Debug::Read(World, EGHParam::PitchHigh));
}

FReply SGHPlanetView::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (bCampOpen) return FReply::Unhandled();
    if (bBagOpen)
    {
        if (!PressedEntry) return FReply::Unhandled();
        UpdateEntryDrag(Mouse.GetScreenSpacePosition());
        // 每帧只在 Tick 计算最后一次移动的预览，避免高回报率鼠标重复求解同一片积木。
        return FReply::Handled();
    }
    if (StrokeStart)
    {
        // 环视模式没有系统光标，累计鼠标位移作为屏幕上的扫掠终点。
        LastPoint = IsMouseLook() ? LastPoint + FVector2D(Mouse.GetCursorDelta()) : FVector2D(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if ((IsMouseLook() || bToolOrbit) && Walker.IsValid())
    {
        RotateView(Mouse.GetCursorDelta());
        return FReply::Handled();
    }
    if (bPressed && (bBuilding || (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Bow)))
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (!HasMouseCapture())
    {
        // Slate 在释放捕获后会合成悬停。没有实际位移时沿用准星或临时转镜前的光标位置。
        if (HasTerrainTool() && FVector2D(Mouse.GetCursorDelta()).IsNearlyZero()) return FReply::Unhandled();
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Unhandled();
    }
    if (bDrillHeld)
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    bDragging |= (Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared() > 16;
    if (HasTerrainTool())
    {
        // 自由光标左键移动超过容差只取消本次点击，不会同时转动相机。
        if (bDragging) LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (bWalking && !bDragging) return FReply::Handled();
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
    const auto Wheel=Mouse.GetWheelDelta()>0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
    if (!bBagOpen && !bCampOpen && Preferences->Resolve(Wheel,Mouse.GetModifierKeys()).IsValid())
    {
        auto Reply=Dispatch(Wheel,Mouse,true,&Mouse);
        Dispatch(Wheel,Mouse,false,&Mouse);
        return Reply;
    }
    if (bWalking && (bBuilding || bPulling || (BlueprintActive() && Blueprints->Aiming())) &&
        Mouse.IsControlDown() && !StrokeStart && !HeldPlacement && !bCampOpen && (!bBagOpen || bPulling))
        return ZoomCamera(Mouse.GetWheelDelta());
    if (BlueprintActive()) return Blueprints->Wheel(Mouse);
    if (bCampOpen) return FReply::Handled();
    if (bBagOpen)
    {
        if (auto Pack = PackWidget.Pin(); Pack && Pack->Wheel(Mouse.GetWheelDelta())) return FReply::Handled();
        if (bPulling && PressedEntry && Mouse.GetWheelDelta() != 0)
            if (const auto Kind = GH::Pack::PartFor(*PressedEntry))
                AdjustPlacement(*Kind, Mouse.GetWheelDelta() > 0 ? 1 : -1, Mouse.IsShiftDown(), Mouse.IsShiftDown() && *Kind == GH::Building::EPart::Foundation);
        return FReply::Handled();
    }
    if (bWalking)
    {
        if (HasTerrainTool() && Mouse.IsShiftDown())
        {
            if ((!bPressed || bDrillHeld) && Mouse.GetWheelDelta() != 0)
            {
                const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem()).GetValue();
                auto& Brush = Brushes[uint8(Tool)];
                const int32 Step = Mouse.GetWheelDelta() > 0 ? 1 : -1;
                Brush.HalfMeters = uint8(FMath::Clamp<int32>(Brush.HalfMeters+Step,FTerrainBrush::MinSteps,Brush.MaxSteps()));
                if (!IsMouseLook() && !bToolOrbit) LastPoint = Mouse.GetScreenSpacePosition();
                AimBrush(AimPoint(),false);
            }
            return FReply::Handled();
        }
        if (bAiming || StrokeStart || (bPressed && HasTerrainTool())) return FReply::Handled();
        if (bBuilding)
        {
            if (bPressed || HeldPlacement || !CanRotate() || Mouse.GetWheelDelta() == 0)
                return FReply::Handled();
            const int32 Step = Mouse.GetWheelDelta() > 0 ? 1 : -1;
            return RotatePart(Step, Mouse.IsShiftDown(), Mouse.IsShiftDown() && Part == GH::Building::EPart::Foundation);
        }
        return ZoomCamera(Mouse.GetWheelDelta());
    }
    Altitude = FMath::Clamp(Altitude * FMath::Pow(Preferences->Get(Setting::Zoom), Mouse.GetWheelDelta()), .05, MaxZoomMeters);
    UpdateCamera();
    return FReply::Handled();
}

FReply SGHPlanetView::ZoomCamera(double Delta)
{
    CameraDistance = FMath::Clamp(CameraDistance * FMath::Pow(
        Preferences->Get(Setting::Zoom), Delta), 5., MaxZoomMeters * 100);
    return FReply::Handled();
}

FReply SGHPlanetView::ToggleLanding()
{
    if (!Player.IsValid() || !Scene.IsValid() || !Scene->IsReady() || !Camera.IsValid()) return FReply::Handled();
    if (!Walker.IsValid())
    {
        Walker = bNetworkPlayer ? Cast<AGHPlanetCharacter>(Player->GetPawn()) : Scene->Land(*Player.Get());
        bLandingFailed = !Walker.IsValid();
        if (bLandingFailed) return FReply::Handled();
        Player->SetViewTarget(Camera.Get());
        Heading = Walker->GetActorForwardVector();
        PreviousUp = Walker->GetActorUpVector();
        if (!Suit.Attach(*Walker.Get()))
        {
            CloseScene();
            bCharacterFailed = true;
            return FReply::Handled();
        }
    }
    ClearWalkInput();
    bWalking = !bWalking;
    Walker->GetMesh()->SetHiddenInGame(false,true);
    if (!bWalking)
    {
        const auto Orbit = (Walker->GetActorLocation() - HomeCenter).Rotation();
        Yaw = Orbit.Yaw;
        Pitch = Orbit.Pitch;
        Altitude = 265;
    }
    UpdateCamera();
    return MouseLook(bWalking && !Preferences->On(Setting::Cursor));
}

void SGHPlanetView::FollowCharacter(double DeltaSeconds)
{
    if (!Walker.IsValid() || !Camera.IsValid()) return;
    // 在球面平行移动相机朝向，避免过极点后偏航反转。
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    const auto Transport = FQuat::FindBetweenNormals(PreviousUp,Up);
    Heading = FVector::VectorPlaneProject(Transport.RotateVector(Heading),Up).GetSafeNormal();
    PreviousUp = Up;
    const auto Tune = [this](EGHParam Id) { return GH::Debug::Read(Walker->GetWorld(), Id); };
    Elevation = FMath::Clamp(Elevation,Tune(EGHParam::PitchLow),Tune(EGHParam::PitchHigh));

    // 对数空间阻尼使从近景到整星的滚轮响应一致。焦点按行星半径从角色过渡到球心。
    const double LogDelta = FMath::Loge(CameraDistance/CurrentDistance);
    CurrentDistance = !Preferences->On(Setting::Smooth) || FMath::Abs(LogDelta) < .0001 ? CameraDistance :
        CurrentDistance * FMath::Exp(LogDelta * (1 - FMath::Exp(-Preferences->Get(Setting::Follow) * DeltaSeconds)));
    const double Scale = FMath::Max(1., Terrain->Radius()/30.);
    const double Focus = FMath::SmoothStep(3500.*Scale,12500.*Scale,CurrentDistance);
    // 朝向随 UE 移动包发送，瞄准时可侧移、倒退而不转身。
    const FVector Facing = CombatForward();
    if (Player.IsValid()) Player->SetControlRotation(Facing.Rotation());
    const double AimSpeed = Tune(EGHParam::AimInterp);
    AimAlpha = FMath::FInterpTo(AimAlpha,bAiming ? 1. : 0.,DeltaSeconds,AimSpeed);

    // 环视时持弓或枪切到右肩上方，给弓身和拉弦肘留出空间。贴身视角逐渐收回偏移。
    // 肩位和高度与右键变焦分开，瞄准时只沿原视线推近，避免近处目标横移。
    const double RangedView = UsesLookCamera() && HasAimWeapon() ? FMath::SmoothStep(100.,230.,CurrentDistance) : 0.;
    RangedAlpha = FMath::FInterpTo(RangedAlpha,RangedView,DeltaSeconds,AimSpeed);
    const double AimDistance = Tune(EGHParam::CameraArm) + 40.*RangedAlpha;
    const double Distance = FMath::Lerp(CurrentDistance,FMath::Min(CurrentDistance,AimDistance),AimAlpha);
    const double Shoulder = Tune(EGHParam::Shoulder)*(1. + .6*RangedAlpha) * FMath::SmoothStep(75.,150.,Distance);
    const double Height = Tune(EGHParam::CameraHeight) + 18.*RangedAlpha;
    const FVector Target = Walker->GetActorLocation() + Up*Height;
    if (const auto* Beast = LockedTarget.Get())
    {
        // 人物直接朝向目标，镜头沿地表最短转角跟进。远程武器补偿右肩偏移，俯仰由鼠标控制。
        double Turn = FMath::Atan2(Facing.Dot(Up.Cross(Heading)),Facing.Dot(Heading));
        if (GH::Planet::IsRanged(Walker->HeldItem()))
        {
            const FVector Delta = FVector::VectorPlaneProject(Beast->GetActorLocation()-Target,Up);
            Turn -= FMath::Asin(FMath::Clamp(Shoulder/FMath::Max(1.,Delta.Size()),-.8,.8));
        }
        Turn = FMath::UnwindRadians(Turn) * (1. - FMath::Exp(-AimSpeed*DeltaSeconds));
        Heading = FQuat(Up,Turn).RotateVector(Heading);
    }
    const FQuat Frame = FRotationMatrix::MakeFromXZ(Heading, Up).ToQuat();
    const FQuat Look = Frame * FRotator(Elevation,0,0).Quaternion();
    // 施工机位只随环视生效，退出后恢复普通机位，仍可用鼠标选点。
    double Lift = 0.;
    if (UsesLookCamera() && (bBuilding || HasTerrainTool()))
    {
        // 常用俯角下维持稳定的等效肩高，避免抬头时相机同时下沉、落点在坡上几乎不动。
        // 沿镜头上方偏移，贴身、仰视和俯视脚下时平滑收回。
        const double Down = -Look.GetForwardVector().Dot(Up);
        Lift = Tune(EGHParam::WorkLift) * FMath::SmoothStep(-.45,.35,Down) * Look.GetUpVector().Dot(Up) *
            FMath::SmoothStep(110.,360.,Distance);
    }
    const FVector Pivot = FMath::Lerp(Target + Look.GetRightVector()*Shoulder + Look.GetUpVector()*Lift,HomeCenter,Focus);
    const FVector Desired = Pivot - Look.GetForwardVector()*Distance;
    // 近景探测整条斜向镜头臂，包括肩侧偏移。遇墙立即拉近，离开后平滑恢复。
    double Limit = 1.;
    if (CurrentDistance <= 850)
    {
        FHitResult Hit;
        if (Camera->GetWorld()->SweepSingleByChannel(Hit,Target,Desired,FQuat::Identity,ECC_Visibility,
            FCollisionShape::MakeSphere(float(Tune(EGHParam::CameraProbe))),FCollisionQueryParams(SCENE_QUERY_STAT(ExplorerCamera),false,Walker.Get())))
            Limit = Hit.Time;
    }
    ArmFraction = CurrentDistance > 850 ? 1. : FMath::Min(Limit,FMath::FInterpTo(ArmFraction,1.,DeltaSeconds,Tune(EGHParam::CameraRecover)));
    const FVector CameraPoint = FMath::Lerp(Target,Desired,ArmFraction);
    // 每次实际开枪就抬镜，包括未命中。只偏转本帧视线，不累加到鼠标俯仰或相机臂。
    double Kick = 0.;
    if (IsMouseLook() && HasKeyboardFocus() && !bBuilding)
    {
        Kick = GH::Planet::GunRecoil(Walker->Hands()).CameraDeg * (1. - .35*AimAlpha) * Preferences->Get(Setting::Shake);
        if (Kick > 0.)
            if (const auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>()) Kick *= FX->ComfortScale();
    }
    Camera->SetActorLocationAndRotation(CameraPoint,Look * FRotator(Kick,0.,0.).Quaternion());
    Camera->GetCameraComponent()->SetFieldOfView(float(FMath::Max(1.,Preferences->Get(Setting::Fov) - Tune(EGHParam::AimFov)*AimAlpha)));
    // 贴墙拉近时连同手中模型一起隐藏。保留收起工具时各组件自身的可见性。
    const bool bClose = ArmFraction * Distance <= 75;
    if (Walker->GetMesh()->bHiddenInGame != bClose) Walker->GetMesh()->SetHiddenInGame(bClose,true);
}

FReply SGHPlanetView::SelectPart(GH::Building::EPart Kind)
{
    Part = Kind;
    Placement = {};
    return SelectAction(EGHBuildAction::Place);
}

void SGHPlanetView::SetBuildAction(EGHBuildAction Action)
{
    // 左键未松开时切换工具，不能用旧点击提交新工具下一帧的预览。
    if (bPressed) bDragging = true;
    StrokeStart.Reset();
    HeldPlacement = 0;
    PendingShot = 0;
    HitFlash = 0;
    Placement.ReleaseSnap();
    ActionMode = Action;
    ClearBrush();
    if (Walker.IsValid() && bBuilding) Walker->Equip(EGHHeldItem::Empty);
    ClearBuildPreview();
}

FReply SGHPlanetView::SelectAction(EGHBuildAction Action)
{
    if (bBagOpen) bBuilding = true;
    SetBuildAction(Action);
    if (bBagOpen)
    {
        bBagOpen = false;
        return MouseLook(bResumeLook);
    }
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::ControlWinch(EGHBuildAction Action)
{
    if (Walker.IsValid() && ActionMode == EGHBuildAction::Winch)
    {
        const auto& Winch = Walker->GetWinch();
        if (Winch.A.Id && (Action == EGHBuildAction::Release || Winch.B.Id))
            Walker->SubmitWinchControl(Action);
    }
    return SelectAction(ActionMode);
}

FText SGHPlanetView::GridModeName() const
{
    if (ActionMode == EGHBuildAction::Fill) return LOCTEXT("GridFill","框填");
    if (ActionMode == EGHBuildAction::Erase) return LOCTEXT("GridErase","框擦");
    return LOCTEXT("GridLine","连铺");
}

FReply SGHPlanetView::SelectOpening(EOpening Shape)
{
    Opening = Shape;
    return SelectAction(EGHBuildAction::Cut);
}

int32 SGHPlanetView::SlotCount(GH::Building::EPart Kind)
{
    using GH::Building::EPart;
    // 角柱与边中柱分别在四个同类位置间换位，任意角位都能转两次选对角。
    if (Kind == EPart::Post || Kind == EPart::Wall || Kind == EPart::Beam) return 4;
    return 0;
}

bool SGHPlanetView::FreePlacement(GH::Building::EPart Kind)
{
    using GH::Building::EPart;
    return Kind == EPart::Foundation || Kind == EPart::Fence || Kind == EPart::Decor;
}

void SGHPlanetView::AdjustPlacement(GH::Building::EPart Kind, int32 Step, bool bRotate, bool bLift)
{
    using namespace GH::Building;
    if (!Walker.IsValid() || Kind == EPart::Stairs) return;
    auto& Input = bPulling ? DragPlacement : Placement;
    const int32 Count = SlotCount(Kind);
    const int32 Degrees = TurnStep(Kind);
    if (!bLift && Preferences->On(Setting::Reverse)) Step=-Step;
    if (bLift)
    {
        if (Kind != EPart::Foundation || Input.TargetId) return;
        Input.LiftSteps = FMath::Clamp(Input.LiftSteps + Step, 0, Tuning(*Walker->GetWorld()).MaxLiftSteps);
    }
    else if (FreePlacement(Kind))
    {
        if (Kind == EPart::Foundation && Input.TargetId) return;
        Input.Turns = (Input.Turns + Step * (Degrees / 15) + 24) % 24;
    }
    else if (Count && (!bRotate || Kind == EPart::Wall))
    {
        if (Kind == EPart::Wall) Step *= Degrees / 90;
        // 同一帧的多次滚轮事件也须从刚选的接点继续切换。
        const int32 Slot = Input.PreferredSlot != INDEX_NONE ? Input.PreferredSlot : Input.LastSlot;
        if (Slot == INDEX_NONE)
        {
            if (Kind == EPart::Wall) Input.Turns = (Input.Turns + Step + 4) % 4;
            return;
        }
        const int32 First = Slot / Count * Count;
        Input.PreferredSlot = First + (Slot + Step + Count) % Count;
    }
    else
    {
        const int32 Increment = Degrees / 15;
        if (Count && Input.PreferredSlot == INDEX_NONE) Input.PreferredSlot = Input.LastSlot;
        Input.Rotation = (Input.Rotation + Step * Increment + 24) % 24;
    }
    ClearBuildPreview();
}

FReply SGHPlanetView::RotatePart(int32 Step, bool bRotate, bool bLift)
{
    if (ActionMode == EGHBuildAction::StrikeJoint)
    {
        JointIndex = 1 - JointIndex;
        return SelectAction(ActionMode);
    }
    if (ActionMode == EGHBuildAction::Cut)
    {
        constexpr int32 Count = int32(EOpening::Arch) + 1;
        return SelectOpening(EOpening((int32(Opening) + Step + Count) % Count));
    }
    if (IsGridTool())
    {
        constexpr EGHBuildAction Modes[] = {EGHBuildAction::Line, EGHBuildAction::Fill, EGHBuildAction::Erase};
        const int32 Index = ActionMode == EGHBuildAction::Line ? 0 : ActionMode == EGHBuildAction::Fill ? 1 : 2;
        return SelectAction(Modes[(Index + Step + 3) % 3]);
    }
    if (!HeldPlacement) AdjustPlacement(Part, Step, bRotate, bLift);
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

int32 SGHPlanetView::SubmitPlacement(const FGHBuildRequest& Request)
{
    if (PendingPlacement || !Walker.IsValid()) return 0;
    PendingPlacement = Walker->SubmitBuild(Request);
    PlacementDeadline = FPlatformTime::Seconds() + GH::Debug::Read(Player->GetWorld(), EGHParam::BuildReply);
    return PendingPlacement;
}

const FGHWallCatalog* SGHPlanetView::WallOptions() const
{
    const auto* State = Walker.IsValid() ? Walker->GetWorld()->GetGameState<AGHGalaxyGameState>() : nullptr;
    return State && State->GetWallCatalog().Version ? &State->GetWallCatalog() : nullptr;
}

bool SGHPlanetView::SamePlacement(const FGHBuildRequest& Shown, const FGHBuildRequest& Current)
{
    // 允许准星在同一吸附槽内移动。独立地基的位置公差与专服落点复核一致。
    return Shown.Action == Current.Action && Shown.Kind == Current.Kind &&
        Shown.Revision == Current.Revision && Shown.TerrainRevision == Current.TerrainRevision &&
        Shown.PlacementRevision == Current.PlacementRevision && Shown.InventoryRevision == Current.InventoryRevision &&
        Shown.WallDefinitionId == Current.WallDefinitionId && Shown.WallCatalogVersion == Current.WallCatalogVersion &&
        Shown.TargetId == Current.TargetId && Shown.Slot == Current.Slot && Shown.HostId == Current.HostId &&
        Shown.Level == Current.Level && Shown.Offset == Current.Offset && Shown.Turns == Current.Turns &&
        Shown.ExpectedRotation == Current.ExpectedRotation && Shown.bFreeGround == Current.bFreeGround &&
        Shown.LiftSteps == Current.LiftSteps && Shown.ExpectedFloor.Equals(Current.ExpectedFloor, 1.) &&
        Shown.BlockTool == Current.BlockTool && Shown.BlockMaterial == Current.BlockMaterial &&
        Shown.StartCell == Current.StartCell && Shown.EndCell == Current.EndCell;
}

void SGHPlanetView::ContinuePlacement()
{
    // 同一时间只提交一件。回执和场景同步可能乱序，必须同时满足才可继续。
    const auto& Reply = Walker->GetBuildReply();
    if (PendingPlacement || Reply.Operation < HeldPlacement) return;
    if (Reply.Operation != HeldPlacement || Reply.Result != GH::Building::EPlacement::Ready)
    {
        HeldPlacement = 0;
        return;
    }
    if (!BuildPreview || BuildPreview->Revision < Reply.Revision || FPlatformTime::Seconds() < NextPlacement) return;
    // 光标模式下只有指针移到新位置才连放，避免相机自动避障时误触。
    if (bPressed && (AimPoint() - PressPoint).SizeSquared() <=
        FMath::Square(GH::Debug::Read(Player->GetWorld(), EGHParam::BuildPixels))) return;
    // 放完后准星可能改为命中新件。视角和人物都没动时不能顺势再造一件。
    if (BuildPreview->Aim.Equals(LastPlacement.Aim, .02) && BuildPreview->Eye.Equals(LastPlacement.Eye, 25.)) return;
    if (BuildPreview->Kind == LastPlacement.Kind && BuildPreview->Level == LastPlacement.Level &&
        BuildPreview->HostId == LastPlacement.HostId && BuildPreview->Slot == LastPlacement.Slot &&
        BuildPreview->Offset == LastPlacement.Offset && BuildPreview->ExpectedRotation == LastPlacement.ExpectedRotation &&
        BuildPreview->ExpectedFloor.Equals(LastPlacement.ExpectedFloor, 1.)) return;
    if (Part == GH::Building::EPart::Foundation && FVector::DistSquared(BuildPreview->Hit, LastPlacement.Hit) <
        FMath::Square(GH::Debug::Read(Player->GetWorld(), EGHParam::BuildGround))) return;
    AimBrush(AimPoint(), true);
}

void SGHPlanetView::ClearBuildPreview()
{
    BuildPreview.Reset();
    Buildings.HidePreview();
}

bool SGHPlanetView::HandleMovementKey(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (Key == EKeys::LeftShift || Key == EKeys::RightShift)
    {
        HeldKeys.Add(Key);
        if (!Event.IsRepeat() && Preferences->On(Setting::SprintToggle)) bSprintLocked=!bSprintLocked;
        Walker->SetSprinting(bSprintLocked || !Preferences->On(Setting::SprintToggle) || bRunLocked);
        return true;
    }
    if (Key == EKeys::C && !bBagOpen && bBuilding && ActionMode == EGHBuildAction::Block)
        return false;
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
    // 优先释放环视或临时转镜，避免同一次 Esc 又返回蓝图上级或打开菜单。
    if (Key == EKeys::Escape && (IsMouseLook() || bToolOrbit))
        return Event.IsRepeat() ? FReply::Handled() : MouseLook(false);
    if (BlueprintActive())
    {
        FReply Reply = Blueprints->Key(Event);
        if (Reply.IsEventHandled()) return Reply;
    }
    if (bWalking && (Key == EKeys::LeftAlt || Key == EKeys::RightAlt))
    {
        HeldKeys.Add(Key);
        if (!Event.IsRepeat() && (bBuilding || bPulling)) ClearBuildPreview();
        return FReply::Handled();
    }
    // 移动键在背包和拖放期间仍交给角色，Ctrl 留给物品拆分。
    if (bWalking && Walker.IsValid())
    {
        if (!bCampOpen && HandleMovementKey(Event)) return FReply::Handled();
        if (bNetworkPlayer && Key == EKeys::L && !Event.IsRepeat())
        {
            if (MeleeId) bMeleeDash = true;
            else Walker->Actions().Input(EGHMotion::Dash);
            return FReply::Handled();
        }
    }
    if (PressedEntry)
    {
        if (Key == EKeys::Escape || Key == EKeys::Tab || Key == EKeys::I || Key == EKeys::B)
            return CancelEntry();
        if (bPulling && Key == EKeys::R && !Event.IsRepeat())
            if (const auto Kind = GH::Pack::PartFor(*PressedEntry)) AdjustPlacement(*Kind, 1, false, false);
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
        if (Key == EKeys::B) return ToggleBag();
        if (!bNetworkPlayer) return FReply::Handled();
        using GH::Pack::EEntry;
        if (Key == EKeys::X && Walker.IsValid())
        {
            Walker->Equip(EGHHeldItem::Empty);
            return FReply::Handled();
        }
        if (Key == EKeys::K) return UseEntry(EEntry::Sword);
        if (Key == EKeys::U) return UseEntry(EEntry::Bow);
        if (Key == EKeys::G) return UseEntry(EEntry::Block);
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
    if (bNetworkPlayer && Key == EKeys::B && !Event.IsRepeat()) return ToggleBag(GH::Pack::EPage::Building);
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
        if (bPressed) bDragging = true;
        return FReply::Handled();
    }
    if (bBuilding && !Event.IsRepeat())
    {
        if (Key == EKeys::T) return SelectAction(EGHBuildAction::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (Key == EKeys::G) return ToggleBlockMode();
        if (ActionMode == EGHBuildAction::Block)
        {
            using FMode = GH::Building::Block::ETool;
            if (Key == EKeys::C) return SwitchBlockMaterial();
            if (Key == EKeys::R)
                return SelectBlockTool(BlockTool == FMode::Repair ? FMode::Place : FMode(uint8(BlockTool) + 1));
        }
        if (ActionMode == EGHBuildAction::Winch)
        {
            if (Key == EKeys::R) return ControlWinch(EGHBuildAction::Reel);
            if (Key == EKeys::X) return ControlWinch(EGHBuildAction::Release);
        }
        if (Key == EKeys::R && CanRotate()) return RotatePart();
    }
    if (Key == EKeys::LeftControl || Key == EKeys::RightControl)
    {
        if (bBuilding) return FReply::Handled();
        if (!Event.IsRepeat() && !StrokeStart && (!bPressed || bBowHeld) && Walker->GetTraversal() == EGHTraversal::None &&
            Walker->GetCharacterMovement()->IsMovingOnGround() && !Walker->bIsCrouched)
        {
            if (MeleeId && Walker->RollCooldown() > 0.f)
                NotifyMelee(INVTEXT("翻滚冷却中，仍可松手出招"));
            else
            {
                SetAim(false);
                Walker->Actions().Input(EGHMotion::Roll);
                if (MeleeId && !Walker->HasPendingRoll() && !Walker->Actions().HasBuffer())
                    NotifyMelee(INVTEXT("当前动作尚不能翻滚"));
            }
        }
        return FReply::Handled();
    }
    return FReply::Unhandled();
}

FReply SGHPlanetView::KeyUp(FKey Key)
{
    if (bWalking && Key == EKeys::Escape) return FReply::Handled();
    if (bWalking && Walker.IsValid() && Key == EKeys::SpaceBar)
    {
        HeldKeys.Remove(EKeys::SpaceBar);
        Walker->StopJumping();
        return FReply::Handled();
    }
    if (!HeldKeys.Remove(Key)) return FReply::Unhandled();
    if ((bBuilding || bPulling) && (Key == EKeys::LeftAlt || Key == EKeys::RightAlt))
        ClearBuildPreview();
    if (Walker.IsValid() && !bRunLocked && !bSprintLocked && !HeldKeys.Contains(EKeys::LeftShift) && !HeldKeys.Contains(EKeys::RightShift))
        Walker->SetSprinting(false);
    return FReply::Handled();
}

void SGHPlanetView::AimBuilding(FVector Eye, FVector Aim, FVector2D Position)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    if (ActionMode == EGHBuildAction::Winch)
    {
        const auto& Winch = Walker->GetWinch();
        FVector A, B;
        const int32 Points = Walker->GetWinchPoints(A, B);
        if (Points != int32(Winch.A.Id != 0) + int32(Winch.B.Id != 0))
        {
            BrushHint = LOCTEXT("AwaitWinch","等待绞盘锚点同步");
            return ClearBuildPreview();
        }
        if (Points == 2)
        {
            BrushHint = FText::Format(Winch.bReeling
                ? LOCTEXT("Reeling","收绳中  ·  间距 {0} 厘米  ·  R 暂停  ·  X 解除")
                : LOCTEXT("ReelPaused","已暂停  ·  间距 {0} 厘米  ·  R 收绳  ·  X 解除"),
                FMath::RoundToInt(FVector::Distance(A,B)));
            return ClearBuildPreview();
        }
        const auto Result = Walker->PreviewWinch(Eye, Aim, Request);
        if (Result != EPlacement::Ready && Result != EPlacement::Miss)
        {
            BrushHint = PlacementMessage(Result);
            return ClearBuildPreview();
        }
        BrushHint = Points ? LOCTEXT("WinchB","左键选择另一构件或残件上的 B 点  ·  X 取消")
                           : LOCTEXT("WinchA","瞄准建筑或残件，左键选择绞盘 A 点");
        if (Result != EPlacement::Ready) return ClearBuildPreview();
        BuildPreview = Request;
        PreviewPoint = Position;
        Buildings.ShowWinchPoint(*Camera.Get(), TerrainMaterial.Get(), Request.Hit, Points ? &A : nullptr);
        return;
    }
    if (ActionMode == EGHBuildAction::StrikeJoint)
    {
        const auto Result = Walker->PreviewJoint(Eye, Aim, JointIndex, Plan, Request);
        if (Result != EPlacement::Ready && Result != EPlacement::BrokenJoint)
        {
            BrushHint = Result == EPlacement::Miss ? LOCTEXT("AimPost","瞄准立柱，查看柱脚接头") : PlacementMessage(Result);
            return ClearBuildPreview();
        }
        const bool bReady = Result == EPlacement::Ready;
        // 已断接头仍可查看，切换前不能再次提交。
        BuildPreview.Reset();
        if (bReady)
        {
            BuildPreview = Request;
            PreviewPoint = Position;
        }
        BrushHint = FText::Format(LOCTEXT("JointStatus","接头 {0}  ·  耐久 {1}/{2}  ·  {3}"),
            JointIndex ? INVTEXT("B") : INVTEXT("A"), JointHealth - Plan.JointDamage(JointIndex), int32(JointHealth),
            bReady ? LOCTEXT("StrikeJoint","左键敲击") : PlacementMessage(Result));
        Buildings.ShowJoint(*Camera.Get(), TerrainMaterial.Get(), Plan, JointIndex);
        return;
    }
    if (ActionMode == EGHBuildAction::Reinforce || ActionMode == EGHBuildAction::DoorFrame)
    {
        const bool bDoor = ActionMode == EGHBuildAction::DoorFrame;
        const auto Result = Walker->PreviewReplacement(Eye, Aim, bDoor, Plan, Request, WallDefinitionId);
        if (Result != EPlacement::Ready && Result != EPlacement::Shortage)
        {
            BrushHint = Result == EPlacement::Miss ? PlacementMessage(EPlacement::NeedWholeWall) : PlacementMessage(Result);
            return ClearBuildPreview();
        }
        if (bDoor) BrushHint = LOCTEXT("DoorHint","改为门框  ·  不承托上方横梁");
        else
        {
            const auto* Catalog = WallOptions();
            const auto* Definition = Catalog ? Catalog->Find(Request.WallDefinitionId) : nullptr;
            if (!Definition) return ClearBuildPreview();
            FString Quote = Definition->Label;
            const auto& Profile = Plan.WallProfile();
            Quote.Appendf(TEXT("  %d kg  承载 %d kN  每格 %d  抗爆 -%d"),
                Profile.MassKg, Profile.CapacityKN, Profile.MaxHP, Profile.BlastReduction);
            for (int32 Item = 0; Item < Definition->Costs.Num(); ++Item)
                if (Definition->Costs[Item])
                    Quote.Appendf(TEXT("  ·  %s ×%d"), GH::Inventory::MaterialName(Item), Definition->Costs[Item]);
            BrushHint = FText::FromString(Quote);
            if (Result == EPlacement::Shortage)
            {
                BrushHint = FText::Format(LOCTEXT("WallShortage","{0}  ·  {1}"), BrushHint, PlacementMessage(Result));
                return ClearBuildPreview();
            }
        }
        BuildPreview = Request;
        PreviewPoint = Position;
        Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, EOutline::Ready);
        return;
    }
    if (ActionMode == EGHBuildAction::Blast)
    {
        TArray<int32> Targets;
        const auto Result = Walker->PreviewBlast(Eye, Aim, Plan, Request, &Targets);
        if (Result != EPlacement::Ready)
        {
            BrushHint = Result == EPlacement::NoChange ? LOCTEXT("NoBlast","范围内没有可爆破的构件") :
                Result == EPlacement::Miss ? LOCTEXT("AimBlast","瞄准静态建筑，查看球形爆破范围") : PlacementMessage(Result);
            return ClearBuildPreview();
        }
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->GetBlastRadius() <= 0.)
        {
            BrushHint = PlacementMessage(EPlacement::Stale);
            return ClearBuildPreview();
        }
        // 只列出直接命中的构件，连锁失支仍由专服裁决。
        const double Radius = State->GetBlastRadius();
        BuildPreview = Request;
        PreviewPoint = Position;
        FString Affected;
        for (int32 I = 0; I < FMath::Min(3, Targets.Num()); ++I)
            Affected += FString::Printf(TEXT(" #%d"), Targets[I]);
        if (Targets.Num() > 3) Affected += TEXT(" …");
        BrushHint = FText::Format(LOCTEXT("BlastRange","左键引爆  ·  半径 {0} 厘米  ·  命中 {1} 件{2}  ·  可能坍塌"),
            Radius, Targets.Num(), FText::FromString(Affected));
        Buildings.ShowBlast(*Camera.Get(), TerrainMaterial.Get(),
            FTransform(Plan.Pose().GetRotation(), Request.Hit, FVector(Radius)));
        return;
    }
    auto& Input = bPulling ? DragPlacement : Placement;
    const bool bFree = (FreePlacement(Part) || Part == EPart::Wall) && !SnapHeld();
    if (bFree && FreePlacement(Part)) Input.ReleaseSnap();
    FText Detail;
    const auto Preview = [&]
    {
        return Walker->PreviewBuild(Eye, Aim, Part, Input.Turns, Plan, Request, bFree, Input.LiftSteps,
            Input.Rotation, Input.PreferredSlot, Input.GuideId, &Detail);
    };
    auto Result = Preview();
    // 离开手选目标后回到自动选点。相同目标上的占位冲突仍保留红框，不能换到另一边。
    if (Input.PreferredSlot != INDEX_NONE &&
        (Input.FloorId != Plan.FloorId || Input.HostId != Plan.HostId || Input.Level != Plan.Level))
    {
        Input.ReleaseSnap();
        Result = Preview();
    }
    const bool bHasPose = !Plan.Floor.Equals(FTransform::Identity);
    Input.TargetId = Request.TargetId;
    Input.FloorId = Plan.FloorId;
    Input.HostId = Plan.HostId;
    Input.Level = Plan.Level;
    Input.LastSlot = bHasPose ? Plan.Slot : INDEX_NONE;
    Input.GuideId = bFree ? 0 : Plan.GuideId;
    if (bHasPose && GH::Debug::Enabled())
        GH::Debug::ObservePlacement(*Walker->GetWorld(), Input.GuideId, Plan.Pose().GetLocation());
    if (!bHasPose) Input.ReleaseSnap();

    if (Result == EPlacement::Ready)
    {
        BuildPreview = Request;
        PreviewPoint = Position;
        if (Part == EPart::Foundation)
        {
            BrushHint = !Detail.IsEmpty() ? Detail : Request.TargetId ?
                LOCTEXT("SnapHint","已对齐地基  ·  松开 Alt 自由放置  ·  Ctrl + 滚轮缩放") :
                FText::Format(LOCTEXT("FloorHint","{0}°  ·  按住 Alt 吸附或原址补建  ·  Shift + 滚轮调高 +{1} 厘米  ·  Ctrl + 滚轮缩放"),
                    Input.Turns * 15, Input.LiftSteps * Tuning(*Walker->GetWorld()).LiftStepCm);
        }
        else if (Part == EPart::Wall)
            BrushHint = FText::Format(LOCTEXT("WallEdge","第 {0} 层  ·  边 {1}/4  ·  相对朝向 {2}°  ·  R / 滚轮转 {3}°  ·  Alt 边缘吸附"),
                int32(Plan.Level) + 1, Plan.Slot + 1, Plan.Slot * 90, TurnStep(Part));
        else if (const int32 Count = SlotCount(Part))
            BrushHint = FText::Format(LOCTEXT("SnapSlot","第 {0} 层  ·  {1} {2}/{3}  ·  Shift + 滚轮原地转向 {4}°"),
                int32(Plan.Level) + 1, Part == EPart::Post ? (Plan.Slot < 4 ? INVTEXT("角柱") : INVTEXT("边中柱")) :
                    INVTEXT("接点"), Plan.Slot % Count + 1, Count, Input.Rotation * 15);
        else if (Part == EPart::Stairs)
            BrushHint = LOCTEXT("StairsHint","已对齐楼梯口  ·  方向由开口固定");
        else if (Part == EPart::Fence)
            BrushHint = FText::Format(LOCTEXT("FenceHint","{0}  ·  滚轮转向 {1}°  ·  按住 Alt 吸附"),
                Request.TargetId ? INVTEXT("已接到墙端") : INVTEXT("自由放置"), Input.Turns * 15);
        else if (Part == EPart::Decor)
            BrushHint = FText::Format(LOCTEXT("DecorHint","第 {0} 层  ·  {1}  ·  {2}°  ·  按住 Alt 对齐"),
                int32(Plan.Level) + 1, Plan.GuideId ? INVTEXT("轴线对齐") : INVTEXT("自由放置"), Input.Turns * 15);
        else
            BrushHint = FText::Format(LOCTEXT("CoverHint","第 {0} 层顶面  ·  滚轮转向 {1}°  ·  {2}"),
                int32(Plan.Level) + 1, Input.Rotation * 15, Part == EPart::StairDeck ?
                    INVTEXT("按箭头选择上楼方向") : INVTEXT("覆盖整块地基"));
    }
    else
    {
        BuildPreview.Reset();
        if (!Detail.IsEmpty()) BrushHint = Detail;
        else if (Result == EPlacement::Uneven && Part == EPart::Foundation && Request.TargetId)
            BrushHint = LOCTEXT("UnevenSnap","相邻地面高差过大  ·  换一侧拼接，或用 Shift + 滚轮调高首块地基");
        else if (bFree && ((Part == EPart::Foundation && (Result == EPlacement::Occupied || Result == EPlacement::Blocked)) ||
            (Part == EPart::Wall && Result == EPlacement::NeedFloor) || (Part == EPart::Fence && Result == EPlacement::Blocked)))
            BrushHint = INVTEXT("请按住 Alt 对齐相邻构件或已拆地基原址");
        else if (Part == EPart::Stairs && (Result == EPlacement::NeedFloor || Result == EPlacement::NeedSupport))
            BrushHint = LOCTEXT("NeedStairDeck","请先建造楼梯口板，再瞄准开口边缘");
        else if (bHasPose && SlotCount(Part))
            BrushHint = FText::Format(LOCTEXT("BlockedSlot","接点 {0}/{1}  ·  {2}  ·  R 换位"),
                Plan.Slot % SlotCount(Part) + 1, SlotCount(Part), PlacementMessage(Result));
        else BrushHint = PlacementMessage(Result);
    }

    if (!bHasPose) return Buildings.HidePreview();
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan,
        Result == EPlacement::Ready ? EOutline::Ready : EOutline::Blocked);
    if (Preferences->On(Setting::Guides) && Plan.GuideId && !bFree)
    {
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Reference = State ? State->GetHomePieces().FindByPredicate(
            [&](const FPiece& Piece) { return Piece.Id == Plan.GuideId && Piece.Fixed(); }) : nullptr;
        if (Reference)
            Buildings.ShowAlignment(*Camera.Get(), TerrainMaterial.Get(), *Reference, Plan);
    }
}

void SGHPlanetView::AimWall(FVector Eye, FVector Aim, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Result = Walker->PreviewWall(StrokeStart ? StrokeStart->Eye : Eye,
        StrokeStart ? StrokeStart->Aim : Aim, Aim, ActionMode, Plan, Request, nullptr,
        ActionMode == EGHBuildAction::Cut ? Opening : EOpening::Free);
    if (Start) *Start = Request;
    BuildPreview.Reset();
    // 从空闲地基起墙时，同一个地基 ID 下还要锁住按下时的那条边。
    if (StrokeStart && Request.TargetId && (StrokeStart->TargetId != Request.TargetId || StrokeStart->Slot != Request.Slot ||
        StrokeStart->PlacementRevision != Request.PlacementRevision ||
        StrokeStart->Revision != Request.Revision || StrokeStart->TerrainRevision != Request.TerrainRevision))
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }
    if (Plan.Cells.IsEmpty())
    {
        if (Result != EPlacement::Miss) BrushHint = PlacementMessage(Result);
        else if (IsOpening()) BrushHint = LOCTEXT("AimOpening","瞄准完整墙面  ·  滚轮换形状  ·  左键开洞");
        else if (!Request.TargetId && IsGridTool() && !RemovesCells())
            BrushHint = LOCTEXT("GridStart","从地基顶面的空闲边缘起墙，或沿已有墙面向上和两侧各延伸 8 格");
        else if (ActionMode == EGHBuildAction::Line)
            BrushHint = LOCTEXT("AimLine","连铺  ·  单击铺一格，或沿墙边向上拖出支撑");
        else if (ActionMode == EGHBuildAction::Fill)
            BrushHint = LOCTEXT("AimFill","框填  ·  从墙边拖到对角，填满相连的空格");
        else if (ActionMode == EGHBuildAction::Erase)
            BrushHint = LOCTEXT("AimErase","框擦  ·  拖到对角，擦除框内墙格");
        else if (!Request.TargetId) BrushHint = LOCTEXT("AimWall","瞄准墙面，按住左键拖动，松开提交");
        else BrushHint = RemovesCells() ? LOCTEXT("NoWall","瞄准墙上仍有材料的位置") : LOCTEXT("NoGap","从残墙边缘向缺口补墙");
        return Buildings.HidePreview();
    }
    EOutline Style = EOutline::Blocked;
    if (Result == EPlacement::Ready)
    {
        BuildPreview = Request;
        Style = RemovesCells() ? EOutline::Cut : EOutline::Ready;
        int32 Changed = 0;
        for (uint8 Cell : Plan.Cells) Changed += Cell;
        const FText Action = IsGridTool() ? GridModeName() : RemovesCells() ? LOCTEXT("Cut","切除") : LOCTEXT("Patch","补回");
        BrushHint = IsOpening() ? FText::Format(LOCTEXT("OpenWall","左键切除 {0} 格  ·  滚轮换形状"), Changed) :
            FText::Format(LOCTEXT("WallChanges","{0} {1} 格  ·  按住左键拖动，松开提交"), Action, Changed);
    }
    else BrushHint = PlacementMessage(Result);
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
}

bool SGHPlanetView::AimRay(FVector2D Position, FVector& Eye, FVector& Aim) const
{
    // 用实际游戏视口换算物理像素，兼容编辑器嵌入窗口和桌面缩放。
    auto* Client = Player->GetWorld()->GetGameViewport();
    const auto View = Client ? Client->GetGameViewportWidget() : nullptr;
    if (!View) return false;
    const auto& Geo = View->GetCachedGeometry();
    if (!Geo.IsUnderLocation(Position)) return false;
    FVector2D Pixels;
    Client->GetViewportSize(Pixels);
    const FVector2D Pixel = FVector2D(Geo.AbsoluteToLocal(Position)) * Pixels / FVector2D(Geo.GetLocalSize());
    if (!Player->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim)) return false;
    if ((!bBuilding && !BlueprintActive()) || !Walker.IsValid()) return true;

    // 截取原相机射线进入施工范围的部分。近场起点随准星移动，不能直接用相机前向代替。
    constexpr double Radius = GH::Building::ViewRadiusCm - 10.;
    const FVector ToBody = Walker->GetActorLocation() - Eye;
    if (ToBody.SizeSquared() <= FMath::Square(Radius)) return true;
    const double Along = ToBody.Dot(Aim);
    const double SpanSq = FMath::Square(Radius) - (ToBody - Along * Aim).SizeSquared();
    if (Along <= 0 || SpanSq <= 0) return false;
    const FVector Near = Eye + Aim * (Along - FMath::Sqrt(SpanSq));
    if (Walker->GetWorld()->LineTraceTestByChannel(Eye, Near, ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(BuildCamera),true,Walker.Get()))) return false;
    Eye = Near;
    return true;
}

void SGHPlanetView::AimBrush(FVector2D Position, bool bApply, FGHBuildRequest* Start)
{
    using namespace GH::Planet;
    const bool bShot = IsShooting();
    if (bApply && !bBuilding && !bShot)
    {
        if (!BrushHit || !BrushHit->Pointer.Equals(Position,.25)) AimBrush(Position,false);
        return SubmitBrush();
    }
    BrushHit.Reset();
    bCanBrush = false;
    ON_SCOPE_EXIT { UpdateBrushMaterial(); };
    BrushHint = FText::GetEmpty();
    if ((bBuilding || bShot) && bApply)
    {
        // 试射按点击当时的光标和相机重新取点。建造仍须复核已经显示的预览。
        if (bShot) AimBrush(Position, false);
        else if ((ActionMode == EGHBuildAction::Place && !HeldPlacement) || ActionMode == EGHBuildAction::Reinforce)
        {
            const auto Shown = BuildPreview;
            AimBrush(Position, false);
            if (!BuildPreview) return;
            if (!Shown || !SamePlacement(*Shown, *BuildPreview))
            {
                BrushHint = LOCTEXT("ConfirmPlacement","预览已更新，请再次确认");
                return;
            }
            BuildPreview = Shown;
        }
        if (Walker.IsValid() && BuildPreview.IsSet() && (Position - PreviewPoint).SizeSquared() <= 16)
        {
            const int32 Operation = ActionMode == EGHBuildAction::Place && !bShot ?
                SubmitPlacement(*BuildPreview) : Walker->SubmitBuild(*BuildPreview);
            if (bShot) PendingShot = Operation;
            else if (Operation && ActionMode == EGHBuildAction::Place)
            {
                Placement.ReleaseSnap();
                PressPoint = Position;
                LastPlacement = *BuildPreview;
                HeldPlacement = Preferences->On(Setting::Continuous) ? Operation : 0;
                NextPlacement = FPlatformTime::Seconds() + Preferences->Get(Setting::Interval);
            }
        }
        ClearBuildPreview();
        return;
    }
    if (!Player.IsValid() || !Walker.IsValid() || (bDragging && !HasTerrainTool())) return ClearBuildPreview();
    const bool bSoil = bBagOpen && PressedEntry && *PressedEntry == GH::Pack::EEntry::Soil;
    const auto Active = bSoil ? TOptional<ETool>(ETool::Fill) : TerrainTool(Walker->HeldItem());
    if (!bBuilding && !bShot && !Active) return ClearBuildPreview();
    // 悬停在右上角菜单时不把准星和地表高亮画到按钮后面。
    if (!IsMouseLook() && !bPulling && !StrokeStart)
    {
        const auto Bar = NavigationBar.Pin();
        if ((Bar && Bar->GetCachedGeometry().IsUnderLocation(Position)) ||
            (Hotbar && Hotbar->GetCachedGeometry().IsUnderLocation(Position))) return ClearBuildPreview();
    }
    if (CurrentDistance > 850 && bShot)
    {
        BrushHint = LOCTEXT("ReturnToShot","拉近镜头后射击");
        return ClearBuildPreview();
    }
    FVector Eye, Aim;
    if (!AimRay(Position, Eye, Aim))
    {
        if (bBuilding) BrushHint = INVTEXT("请瞄准角色附近的可见位置  ·  Ctrl + 滚轮缩放");
        return ClearBuildPreview();
    }
    // 远景拖动的两条射线原点不同。按真实命中点折回按下时的视点，保持同一笔的起点。
    if (StrokeStart && CurrentDistance > 850 && !Eye.Equals(StrokeStart->Eye, 1.))
    {
        FHitResult End;
        const bool bHit = Walker->GetWorld()->LineTraceSingleByChannel(End, Eye, Eye + Aim * 3000., ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildDrag),true,Walker.Get()));
        const FVector Target = bHit ? End.ImpactPoint : Eye + Aim * (StrokeStart->Hit - Eye).Dot(Aim);
        Aim = (Target - StrokeStart->Eye).GetSafeNormal();
    }
    if (!bShot && !bBuilding)
    {
        AimTerrain(Eye,Aim,Position,Brushes[uint8(Active.GetValue())]);
        return;
    }
    if (bShot || ActionMode == EGHBuildAction::Block) return AimBlock(Eye, Aim, Position, Start);
    if (IsWallTool())
    {
        PreviewPoint = Position;
        return AimWall(Eye, Aim, Start);
    }
    AimBuilding(Eye, Aim, Position);
}

void SGHPlanetView::AimTerrain(FVector Eye, FVector Aim, FVector2D Position, FTerrainBrush Settings)
{
    using namespace GH::Planet;
    const ETool Tool = Settings.Tool;
    Settings.Tune(Walker->GetWorld());
    const FVector Body = Walker->GetActorLocation();
    const double CameraRange = FVector::Dist(Eye,Body);
    FHitResult Hit;
    EBrushResult Result = EBrushResult::Miss;
    if (CameraRange <= 850.) Result = Walker->TraceBrush(Settings,Eye,Aim,Hit);
    if (CameraRange > 850. || !Hit.bBlockingHit)
    {
        // 用实际镜头找到最前方的面。远景只回传该面之前的短射线，避免大坐标在网络量化后偏离。
        const double Length = CameraRange + 200.*(Terrain->Radius() + FHomeTerrain::MaxRelief);
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(TerrainPointer),false,Walker.Get());
        if (Walker->GetWorld()->LineTraceSingleByChannel(Hit,Eye,Eye+Aim*Length,ECC_Visibility,Query))
        {
            if (FVector::DistSquared(Hit.ImpactPoint,Body) > FMath::Square(Settings.RangeCm))
                Result = EBrushResult::TooFar;
            else
            {
                Eye = Hit.ImpactPoint - Aim * FMath::Min(double(Hit.Distance),FTerrainBrush::ProbeCm);
                Result = Walker->TraceBrush(Settings,Eye,Aim,Hit);
            }
        }
    }
    if (Hit.bBlockingHit)
    {
        const bool bSurface = Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"));
        if (bSurface) Settings.FitSurface(Hit,Aim);
        const uint8 Resource = bSurface ? Terrain->SurfaceMaterial((Hit.ImpactPoint-HomeCenter)/100.,Hit.ImpactNormal)
                                        : uint8(GH::Inventory::ResourceCount);
        BrushHit = FBrushTarget{Eye,Aim,Hit.ImpactPoint,Position,Settings,bSurface,Resource,0};
    }
    bCanBrush = Result == EBrushResult::Ready;
    switch (Result)
    {
    case EBrushResult::Miss:
        BrushHint = Tool == ETool::Dig ? INVTEXT("请瞄准地形、落石或建筑") :
            Hit.bBlockingHit ? LOCTEXT("NotGround","请指向地表") : LOCTEXT("NoHit","未对准地面");
        return;
    case EBrushResult::TooFar: BrushHint = FText::Format(LOCTEXT("TooFar", "请靠近目标，施工距离为 {0} 米"), FText::AsNumber(Settings.RangeCm / 100.)); return;
    case EBrushResult::Overlap: BrushHint = LOCTEXT("Overlap", "填土会覆盖角色、岩块或建筑，请调整位置"); return;
    case EBrushResult::Blocked: BrushHint = LOCTEXT("Blocked", "前方有遮挡，请调整位置"); return;
    case EBrushResult::Ready: break;
    }
    if (!BrushHit) { bCanBrush = false; return; }
    if (!BrushHit->bTerrain)
    {
        if (auto* Rock = Cast<AGHFallenRock>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = INDEX_NONE;
            BrushHit->MovingTarget = Rock;
            BrushHint = INVTEXT("破碎岩块");
            return;
        }
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || !State->IsBuildingReady()) { bCanBrush = false; return; }
        BrushHit->BuildVersion = State->GetBuildRevision();
        if (auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = Group->GetGroupId();
            BrushHit->MovingTarget = Group;
            BrushHint = INVTEXT("切削建筑残件");
        }
        else if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            Box && State->GetHomePieces().IsValidIndex(Box->PieceIndex))
        {
            BrushHit->TargetPiece = State->GetHomePieces()[Box->PieceIndex].Id;
            BrushHint = INVTEXT("局部拆除");
        }
        else bCanBrush = false;
        return;
    }
    const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    const bool bFree = Bag && Bag->GetSnapshot().bFreeTerrain;
    if (!Bag || !Bag->GetSnapshot().Revision || (Tool != ETool::Fill && !bFree && Bag->IsPending()))
    {
        bCanBrush = false;
        BrushHint = LOCTEXT("WaitInventory","正在同步材料");
        return;
    }
    BrushHit->InventoryRevision = Bag->GetSnapshot().Revision;
    using namespace GH::Inventory;
    if (Tool == ETool::Fill)
        BrushHint = LOCTEXT("FreeFill","填充  ·  不消耗材料");
    else
    {
        const auto Item = BrushHit->Material;
        FString Hint = Item < ResourceCount ? GH::Inventory::MaterialName(Item) : TEXT("");
        if (Settings.Tool == ETool::Tunnel) Hint += FString::Printf(TEXT("   ·   沿瞄准方向开凿 %g 米"),Settings.LengthM);
        if (bFree) Hint += TEXT("   ·   采集无上限");
        BrushHint = FText::FromString(Hint);
    }
}

void SGHPlanetView::ClearWalkInput()
{
    ResetPointerInput();
    if (LockedEncounter) SetCombatTarget(nullptr);
    CancelBowInput();
    CancelMelee();
    if (Walker.IsValid()) Walker->Actions().ClearBuffer();
    if (PressedEntry) ResetEntryDrag();
    ClearBrush();
    HeldKeys.Reset();
    PressedActions.Reset();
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
    ClearWalkInput();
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

#undef LOCTEXT_NAMESPACE
