#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHWinch.h"
#include "Planet/GHPlanetMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHFallenRock.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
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
#include "Rendering/DrawElements.h"
#include "Widgets/SViewport.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

namespace
{
    using GH::Planet::HomeCenter;
    constexpr double MaxZoomMeters = 60000;
}

void SGHPlanetView::Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home)
{
    Player = Controller;
    bNetworkPlayer = Controller->GetNetMode() == NM_Client;
    auto* State = Controller->GetWorld()->GetGameState<AGHGalaxyGameState>();
    TerrainMaterial.Reset(LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly")));
    if (State && TerrainMaterial.IsValid())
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
                if (!Surface || Surface->GetMesh()->Attributes()->HasPrimaryColors()) return;
                Surface->SetMaterial(0, TerrainMaterial.Get());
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
                Surface.SetMaterial(0, TerrainMaterial.Get());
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
        return IsMouseLook() ? EMouseCursor::None : EMouseCursor::Crosshairs;
    }));
    bAutoLand = Args._AutoLand;
    ReturnToChart = Args._OnReturn;
    ChildSlot[BuildHUD(Home)];
}

void SGHPlanetView::DressExplorer(AActor* Actor)
{
    if (auto* Character = Cast<AGHPlanetCharacter>(Actor))
        if (!GH::Planet::FExplorerSuit::Dress(*Character)) bCharacterFailed = true;
}

void SGHPlanetView::Tick(const FGeometry& Geometry, double, float DeltaSeconds)
{
    // 联机接管角色时，延迟到达的视角切换可能把本地相机换回角色。
    if (bNetworkPlayer && Camera.IsValid() && Player.IsValid() && Player->GetViewTarget() != Camera.Get())
        Player->SetViewTarget(Camera.Get());
    if (bNetworkPlayer && Camera.IsValid())
        Buildings.UpdateWinches(*Camera.Get(), TerrainMaterial.Get());
    if (Walker.IsValid())
    {
        Suit.UpdateShadow(*Walker.Get());
        if (bWalking)
        {
            // 拖动施工期间固定透视投影，两条射线共用按下时的视点。
            if (!StrokeStart) FollowCharacter(DeltaSeconds);
            HitFlash = FMath::Max(0.f, HitFlash - DeltaSeconds);
            const auto& Reply = Walker->GetBuildReply();
            if (PendingShot && Reply.Operation >= PendingShot)
            {
                if (Reply.Operation == PendingShot && Reply.Action == EGHBuildAction::Block &&
                    Reply.Result == GH::Building::EPlacement::Ready && !Reply.bReplay)
                    HitFlash = .16f;
                PendingShot = 0;
            }
            if (bBagOpen) return;
            AimBrush(AimPoint(), false);
            const auto Held = [this](FKey Key, FKey Arrow) { return HeldKeys.Contains(Key) || HeldKeys.Contains(Arrow); };
            const double Forward = Held(EKeys::W,EKeys::Up) - Held(EKeys::S,EKeys::Down);
            const double Right = Held(EKeys::D,EKeys::Right) - Held(EKeys::A,EKeys::Left);
            const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
            Walker->AddMovementInput((Heading * Forward + Up.Cross(Heading) * Right).GetSafeNormal());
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

FVector2D SGHPlanetView::AimPoint() const
{
    const auto& Geo = GetCachedGeometry();
    return IsMouseLook() && !StrokeStart ? FVector2D(Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f)) : LastPoint;
}

FReply SGHPlanetView::MouseLook(bool bEnable)
{
    bDragging = bPressed = false;
    StrokeStart.Reset();
    ClearBuildPreview();
    auto Reply = FReply::Handled().SetUserFocus(SharedThis(this));
    if (!bEnable) return Reply.ReleaseMouseCapture().ReleaseMouseLock();
    // 后台自动化仅在 Slate 内捕获，避免锁定开发者的系统光标。
    if (FApp::IsUnattended()) return Reply.CaptureMouse(SharedThis(this));
    return Reply.UseHighPrecisionMouseMovement(SharedThis(this)).LockMouseToWidget(SharedThis(this));
}

FReply SGHPlanetView::ToggleBag()
{
    if (!bBagOpen)
    {
        bResumeLook = IsMouseLook();
        ClearWalkInput();
        PreviewRadius = 0;
    }
    bBagOpen = !bBagOpen;
    return MouseLook(!bBagOpen && bResumeLook);
}

FReply SGHPlanetView::LeaveHome()
{
    auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
    CloseScene();
    ReturnToChart.ExecuteIfBound();
    return Reply;
}

FReply SGHPlanetView::OnMouseButtonDown(const FGeometry&, const FPointerEvent& Mouse)
{
    if (bBagOpen) return FReply::Handled();
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton) return MouseLook(!IsMouseLook());
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (bWalking && (IsWallTool() || IsBlockDrag()))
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
    if (IsMouseLook())
    {
        AimBrush(AimPoint(), true);
        return FReply::Handled();
    }
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    bPressed = true;
    bDragging = false;
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

FReply SGHPlanetView::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Mouse)
{
    if (bBagOpen) return FReply::Handled();
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton) return FReply::Handled();
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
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
    if (bWalking && bPressed && !bDragging && HasMouseCapture() &&
        (Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared() <= 16)
    {
        AimBrush(Mouse.GetScreenSpacePosition(), true);
    }
    bPressed = false;
    return FReply::Handled().ReleaseMouseCapture();
}

void SGHPlanetView::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    bDragging = bPressed = false;
    StrokeStart.Reset();
    ClearBuildPreview();
}

void SGHPlanetView::RotateView(FVector2D Delta)
{
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    Heading = Heading.RotateAngleAxis(FMath::RadiansToDegrees(Delta.X * .006), Up);
    // 角度只归一化，不在头顶或脚下截断。
    Elevation = FRotator::NormalizeAxis(Elevation - FMath::RadiansToDegrees(Delta.Y * .005));
}

FReply SGHPlanetView::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
{
    if (StrokeStart)
    {
        // 环视模式没有系统光标，累计鼠标位移作为屏幕上的扫掠终点。
        LastPoint = IsMouseLook() ? LastPoint + FVector2D(Mouse.GetCursorDelta()) : FVector2D(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if (IsMouseLook() && Walker.IsValid())
    {
        RotateView(Mouse.GetCursorDelta());
        return FReply::Handled();
    }
    if (!HasMouseCapture())
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Unhandled();
    }
    bDragging |= (Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared() > 16;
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
    if (bBagOpen) return FReply::Handled();
    if (bWalking)
    {
        // Nautilus 每格缩放至 82%。以厘米计，近端允许进入人物，远端沿用 60 km 数值保护。
        CameraDistance = FMath::Clamp(CameraDistance * FMath::Pow(.82, double(Mouse.GetWheelDelta())), 5., MaxZoomMeters * 100);
        return FReply::Handled();
    }
    Altitude = FMath::Clamp(Altitude * FMath::Pow(.82, Mouse.GetWheelDelta()), .05, MaxZoomMeters);
    UpdateCamera();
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
    Walker->GetMesh()->SetVisibility(true);
    PreviewRadius = 0;
    if (!bWalking)
    {
        const auto Orbit = (Walker->GetActorLocation() - HomeCenter).Rotation();
        Yaw = Orbit.Yaw;
        Pitch = Orbit.Pitch;
        Altitude = 265;
    }
    UpdateCamera();
    return MouseLook(bWalking);
}

void SGHPlanetView::FollowCharacter(double DeltaSeconds)
{
    if (!Walker.IsValid() || !Camera.IsValid()) return;
    // 在球面平行移动相机朝向，避免过极点后偏航反转。
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    const auto Transport = FQuat::FindBetweenNormals(PreviousUp,Up);
    Heading = FVector::VectorPlaneProject(Transport.RotateVector(Heading),Up).GetSafeNormal();
    PreviousUp = Up;
    const FQuat Frame = FRotationMatrix::MakeFromXZ(Heading, Up).ToQuat();
    const FQuat Look = Frame * FRotator(Elevation,0,0).Quaternion();

    // 对数空间阻尼使从近景到整星的滚轮响应一致。焦点按行星半径从角色过渡到球心。
    const double LogDelta = FMath::Loge(CameraDistance/CurrentDistance);
    CurrentDistance = FMath::Abs(LogDelta) < .0001 ? CameraDistance :
        CurrentDistance * FMath::Exp(LogDelta * (1 - FMath::Exp(-9. * DeltaSeconds)));
    const double Scale = FMath::Max(1., Terrain->Radius()/30.);
    const double Focus = FMath::SmoothStep(3500.*Scale,12500.*Scale,CurrentDistance);
    // 环视施工时让肩膀避开准星。近到第一人称时回到角色中心。
    const double Shoulder = IsMouseLook() ? 50. * FMath::SmoothStep(75., 150., CurrentDistance) : 0.;
    const FVector Target = Walker->GetActorLocation() + Up*25 + Look.GetRightVector()*Shoulder;
    const FVector Pivot = FMath::Lerp(Target, HomeCenter, Focus);
    Camera->SetActorLocationAndRotation(Pivot - Look.GetForwardVector()*CurrentDistance, Look);
    Camera->GetCameraComponent()->SetFieldOfView(90.f);
    Walker->GetMesh()->SetVisibility(CurrentDistance > 75);
}

FReply SGHPlanetView::ToggleBuilding()
{
    bBuilding = !bBuilding;
    PreviewRadius = 0;
    return SelectPart(Part);
}

FReply SGHPlanetView::SelectPart(GH::Building::EPart Kind)
{
    Part = Kind;
    Turns = 0;
    return SelectAction(EGHBuildAction::Place);
}

FReply SGHPlanetView::SelectAction(EGHBuildAction Action)
{
    // 左键未松开时切换工具，不能用旧点击提交新工具下一帧的预览。
    if (bPressed) bDragging = true;
    StrokeStart.Reset();
    PendingShot = 0;
    HitFlash = 0;
    ActionMode = Action;
    ClearBuildPreview();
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

FReply SGHPlanetView::RotatePart()
{
    if (ActionMode == EGHBuildAction::Line) return SelectAction(EGHBuildAction::Fill);
    if (ActionMode == EGHBuildAction::Fill) return SelectAction(EGHBuildAction::Erase);
    if (ActionMode == EGHBuildAction::Erase) return SelectAction(EGHBuildAction::Line);
    Turns = (Turns + 1) % 24;
    return SelectAction(ActionMode);
}

void SGHPlanetView::ClearBuildPreview()
{
    BuildPreview.Reset();
    Buildings.HidePreview();
}

FReply SGHPlanetView::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (bWalking && (Key == EKeys::I || (bBagOpen && Key == EKeys::Escape)))
        return Event.IsRepeat() ? FReply::Handled() : ToggleBag();
    if (bBagOpen) return FReply::Handled();
    if (Key == EKeys::M && !Event.IsRepeat()) return LeaveHome();
    if (Key == EKeys::Home && !bWalking && !Event.IsRepeat()) return ToggleLanding();
    if (!bWalking || !Walker.IsValid()) return FReply::Unhandled();
    if (Key == EKeys::Escape) return Event.IsRepeat() ? FReply::Handled() : MouseLook(!IsMouseLook());
    if (Key == EKeys::V)
    {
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
    if (Key == EKeys::LeftShift || Key == EKeys::RightShift)
    {
        HeldKeys.Add(Key);
        Walker->SetSprinting(true);
        return FReply::Handled();
    }
    if (bNetworkPlayer && Key == EKeys::B && !Event.IsRepeat()) return ToggleBuilding();
    if (bBuilding && !Event.IsRepeat())
    {
        using GH::Building::EPart;
        if (Key == EKeys::One) return SelectPart(EPart::Foundation);
        if (Key == EKeys::Two) return SelectPart(EPart::Wall);
        if (Key == EKeys::Three) return SelectPart(EPart::Post);
        if (Key == EKeys::Four) return SelectPart(EPart::Beam);
        if (Key == EKeys::Five) return SelectPart(EPart::Roof);
        if (Key == EKeys::Six) return SelectAction(EGHBuildAction::Dismantle);
        if (Key == EKeys::Seven) return SelectAction(EGHBuildAction::Cut);
        if (Key == EKeys::Eight) return SelectAction(EGHBuildAction::Patch);
        if (Key == EKeys::Nine) return SelectAction(EGHBuildAction::Line);
        if (Key == EKeys::Zero) return SelectAction(EGHBuildAction::Blast);
        if (Key == EKeys::T) return SelectAction(EGHBuildAction::Winch);
        if (Key == EKeys::G) return ToggleBlockMode();
        if (ActionMode == EGHBuildAction::Block)
        {
            using FMode = GH::Building::Block::ETool;
            if (Key == EKeys::C) return SwitchBlockMaterial();
            if (Key == EKeys::R)
                return SelectBlockTool(BlockTool == FMode::Shoot ? FMode::Place : FMode(uint8(BlockTool) + 1));
        }
        if (ActionMode == EGHBuildAction::Winch)
        {
            if (Key == EKeys::R) return ControlWinch(EGHBuildAction::Reel);
            if (Key == EKeys::X) return ControlWinch(EGHBuildAction::Release);
        }
        if (Key == EKeys::R && CanRotate()) return RotatePart();
    }
    if (Key == EKeys::SpaceBar)
    {
        if (!Event.IsRepeat() && Walker->GetCharacterMovement()->IsMovingOnGround()) Walker->Jump();
        return FReply::Handled();
    }
    if (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right)
    {
        HeldKeys.Add(Key);
        return FReply::Handled();
    }
    return FReply::Unhandled();
}

FReply SGHPlanetView::OnKeyUp(const FGeometry&, const FKeyEvent& Event)
{
    if (bWalking && Event.GetKey() == EKeys::Escape) return FReply::Handled();
    if (bWalking && Walker.IsValid() && Event.GetKey() == EKeys::SpaceBar)
    {
        Walker->StopJumping();
        return FReply::Handled();
    }
    if (!HeldKeys.Remove(Event.GetKey())) return FReply::Unhandled();
    if (Walker.IsValid() && !HeldKeys.Contains(EKeys::LeftShift) && !HeldKeys.Contains(EKeys::RightShift))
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
    if (ActionMode == EGHBuildAction::Blast)
    {
        const auto Result = Walker->PreviewBlast(Eye, Aim, Plan, Request);
        if (Result != EPlacement::Ready)
        {
            BrushHint = Result == EPlacement::Miss ? LOCTEXT("AimBlast","瞄准静态建筑，查看球形爆破范围")
                                                   : PlacementMessage(Result);
            return ClearBuildPreview();
        }
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->GetBlastRadius() <= 0.)
        {
            BrushHint = PlacementMessage(EPlacement::Stale);
            return ClearBuildPreview();
        }
        // 球心与提交共用同一次命中。只显示范围，受损部位由服务端结算。
        const double Radius = State->GetBlastRadius();
        BuildPreview = Request;
        PreviewPoint = Position;
        BrushHint = FText::Format(LOCTEXT("BlastRange","左键引爆  ·  半径 {0} 厘米  ·  可能引发坍塌"), Radius);
        Buildings.ShowBlast(*Camera.Get(), TerrainMaterial.Get(),
            FTransform(Plan.Pose().GetRotation(), Request.Hit, FVector(Radius)));
        return;
    }
    if (ActionMode == EGHBuildAction::Dismantle)
    {
        const auto Result = Walker->PreviewDismantle(Eye, Aim, Plan, Request);
        if (Result != EPlacement::Ready)
        {
            BrushHint = Result == EPlacement::Miss ? LOCTEXT("AimRemoval","瞄准要拆除的构件或要整组清理的残件")
                                                   : PlacementMessage(Result);
            return ClearBuildPreview();
        }
        const auto* Group = Request.GroupId && Scene.IsValid() ? Scene->FindDebris(Request.GroupId) : nullptr;
        if (Request.GroupId && (!Group || !Group->IsActiveGroup()))
        {
            BrushHint = PlacementMessage(EPlacement::Stale);
            return ClearBuildPreview();
        }
        // 命中残件时红框和提示覆盖整组，点击只提交预览时的目标 ID。
        BrushHint = Group ? FText::Format(LOCTEXT("RemoveGroup","左键清理残件组 #{0} 的全部 {1} 件"),
                                         Request.GroupId, Group->GetMembers().Num())
                          : FText::Format(LOCTEXT("RemoveSupport","左键拆除构件 #{0}，可能导致其他构件脱落"),
                                         Request.TargetId);
        BuildPreview = Request;
        PreviewPoint = Position;
        Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, EOutline::Blocked, Group);
        return;
    }
    const auto Result = Walker->PreviewBuild(Eye, Aim, Part, Turns, Plan, Request);
    if (Result == EPlacement::Ready)
    {
        BuildPreview = Request;
        PreviewPoint = Position;
        BrushHint = Part == EPart::Foundation ? LOCTEXT("FloorHint","地面自由放置  ·  瞄准已有地基可拼接")
            : Part == EPart::Post ? LOCTEXT("CornerHint","吸附到最近的角") : Part == EPart::Roof ?
                LOCTEXT("RoofHint","覆盖整块地基") : LOCTEXT("EdgeHint","吸附到最近的边");
    }
    else
    {
        BuildPreview.Reset();
        BrushHint = PlacementMessage(Result);
    }
    if (!Plan.Floor.Equals(FTransform::Identity))
        Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan,
            Result == EPlacement::Ready ? EOutline::Ready : EOutline::Blocked);
    else Buildings.HidePreview();
}

void SGHPlanetView::AimWall(FVector Aim, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Result = Walker->PreviewWall(StrokeStart ? StrokeStart->Eye : Camera->GetActorLocation(),
        StrokeStart ? StrokeStart->Aim : Aim, Aim, ActionMode, Plan, Request);
    if (Start) *Start = Request;
    BuildPreview.Reset();
    // 从空闲地基起墙时，同一个地基 ID 下还要锁住按下时的那条边。
    if (StrokeStart && Request.TargetId && (StrokeStart->TargetId != Request.TargetId || StrokeStart->Slot != Request.Slot ||
        StrokeStart->Revision != Request.Revision || StrokeStart->TerrainRevision != Request.TerrainRevision))
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }
    if (Plan.Cells.IsEmpty())
    {
        if (Result != EPlacement::Miss) BrushHint = PlacementMessage(Result);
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
        BrushHint = FText::Format(LOCTEXT("WallChanges","{0} {1} 格  ·  按住左键拖动，松开提交"), Action, Changed);
    }
    else BrushHint = PlacementMessage(Result);
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
}

void SGHPlanetView::AimBrush(FVector2D Position, bool bApply, FGHBuildRequest* Start)
{
    using namespace GH::Planet;
    PreviewRadius = 0;
    BrushHint = FText::GetEmpty();
    if (bBuilding && bApply)
    {
        // 只提交玩家看过的有效预览。点击期间若建筑或地形变化，交给服务端按原版本拒绝。
        if (Walker.IsValid() && BuildPreview.IsSet() && (Position - PreviewPoint).SizeSquared() <= 16)
        {
            const int32 Operation = Walker->SubmitBuild(*BuildPreview);
            if (ActionMode == EGHBuildAction::Block && BlockTool == GH::Building::Block::ETool::Shoot)
                PendingShot = Operation;
        }
        ClearBuildPreview();
        return;
    }
    if (!Player.IsValid() || !Walker.IsValid() || bDragging) return ClearBuildPreview();
    if (CurrentDistance > 850)
    {
        BrushHint = LOCTEXT("ReturnToWork","Home  返回角色后施工");
        return ClearBuildPreview();
    }
    // 用实际游戏视口换算物理像素，兼容编辑器嵌入窗口和桌面缩放。
    auto* Client = Player->GetWorld()->GetGameViewport();
    const auto View = Client ? Client->GetGameViewportWidget() : nullptr;
    if (!View) return ClearBuildPreview();
    const auto& Geo = View->GetCachedGeometry();
    if (!Geo.IsUnderLocation(Position)) return ClearBuildPreview();
    FVector2D Pixels;
    Client->GetViewportSize(Pixels);
    const FVector2D Pixel = FVector2D(Geo.AbsoluteToLocal(Position)) * Pixels / FVector2D(Geo.GetLocalSize());
    FVector Eye, Aim;
    if (!Player->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim)) return ClearBuildPreview();
    if (ActionMode == EGHBuildAction::Block) return AimBlock(Eye, Aim, Position, Start);
    if (IsWallTool()) return AimWall(Aim, Start);
    if (bBuilding) return AimBuilding(Eye, Aim, Position);
    FHitResult Hit;
    const auto Result = Walker->TraceBrush(Tool, Eye, Aim, Hit);
    switch (Result)
    {
    case EBrushResult::Miss: return;
    case EBrushResult::TooFar: BrushHint = LOCTEXT("TooFar", "请靠近目标，施工距离为 12 米"); return;
    case EBrushResult::Overlap: BrushHint = LOCTEXT("Overlap", "填土会覆盖角色、岩块或建筑，请调整位置"); return;
    case EBrushResult::Blocked: BrushHint = LOCTEXT("Blocked", "前方有遮挡，请调整位置"); return;
    case EBrushResult::Ready: break;
    }
    if (bApply)
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Bag && !Bag->IsPending())
            Walker->ServerEditTerrain(uint8(Tool), Eye, Aim, Hit.ImpactPoint, Bag->GetSnapshot().Revision);
        return;
    }
    using namespace GH::Inventory;
    if (Tool == ETool::Fill) BrushHint = LOCTEXT("FillCost", "优先消耗泥土，不足时消耗石材");
    else
    {
        const auto Item = Terrain->SurfaceMaterial((Hit.ImpactPoint - HomeCenter) / 100., Hit.ImpactNormal);
        FString Hint = Item < ResourceCount ? Resources[Item].Name : TEXT("");
        if (Tool == ETool::Tunnel) Hint += TEXT("   ·   沿瞄准方向开凿 5 米");
        BrushHint = FText::FromString(Hint);
    }
    FVector2D Edge;
    if (Player->ProjectWorldLocationToScreen(Hit.ImpactPoint +
        Camera->GetActorRightVector() * (FHomeTerrain::BrushRadius * 100), Edge) && Pixels.X > 0)
    {
        PreviewRadius = float((Edge - Pixel).Size() * GetCachedGeometry().GetLocalSize().X / Pixels.X);
    }
}

int32 SGHPlanetView::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
    DrawInstruments(Geo, Out, Layer);
    Layer += 3;
    if (!bWalking || IsMouseLook() || PreviewRadius <= 0 || !Geo.IsUnderLocation(AimPoint()))
        return SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer, Style, Enabled);
    const FVector2f Center(Geo.AbsoluteToLocal(AimPoint()));
    // 以实际施工范围绘制四段弧线，保留瞄准点附近的地表细节。
    const FLinearColor Color = Tool == GH::Planet::ETool::Fill ? FColor(78,248,238) : FColor(255,197,106);
    for (int32 Q = 0; Q < 4; ++Q)
    {
        TArray<FVector2f> Arc;
        for (int32 I = -10; I <= 10; ++I)
        {
            const float Angle = Q * UE_HALF_PI + I * .049f;
            Arc.Add(Center + PreviewRadius * FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)));
        }
        FSlateDrawElement::MakeLines(Out, Layer, Geo.ToPaintGeometry(), MoveTemp(Arc), ESlateDrawEffect::None,
            Color.CopyWithNewOpacity(.8f), true, 1.4f);
    }
    FSlateDrawElement::MakeLines(Out, Layer, Geo.ToPaintGeometry(),
        {Center - FVector2f(2, 0), Center + FVector2f(2, 0)}, ESlateDrawEffect::None, Color, true, 4.f);
    return SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer + 1, Style, Enabled);
}

void SGHPlanetView::ClearWalkInput()
{
    StrokeStart.Reset();
    ClearBuildPreview();
    HeldKeys.Reset();
    bPressed = bDragging = false;
    if (Walker.IsValid())
    {
        Walker->StopJumping();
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
    ClearWalkInput();
    if (SpawnHandle.IsValid() && Player.IsValid() && Player->GetWorld())
    {
        Player->GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle);
        SpawnHandle.Reset();
    }
    if (Walker.IsValid()) Walker->GetMesh()->SetVisibility(true);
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
    CloseScene();
}

#undef LOCTEXT_NAMESPACE
