#include "Planet/SGHPlanetView.h"
#include "Async/Async.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Layout/WidgetPath.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHFallenRock.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SViewport.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

namespace
{
    // 在 Entry 空场景中避开默认出生点。镜头和地表共用一个瞬态 Actor，地表保持世界坐标。
    const FVector HomeCenter(0, 0, 100000);
    constexpr double MaxZoomMeters = 60000;
}

void SGHPlanetView::Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home)
{
    Player = Controller;
    Terrain = Controller->GetWorld()->GetGameState<AGHGalaxyGameState>()->GetHomeTerrain();
    // 只读快照允许玩家在生成过程中离开并再次进入家园。
    Pending = Async(EAsyncExecution::ThreadPool, [Field = *Terrain]
    {
        return GH::Planet::BuildChunks(Field, Field.Chunks());
    });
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

void SGHPlanetView::Tick(const FGeometry& Geometry, double, float DeltaSeconds)
{
    if (Walker.IsValid())
    {
        Suit.UpdateShadow(*Walker.Get());
        if (bWalking)
        {
            FollowCharacter(DeltaSeconds);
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
    if (!Pending.IsValid() || !Pending.IsReady() || !Player.IsValid()) return;
    auto Built = Pending.Get();
    Pending = {};
    auto* Material = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly"));
    if (!Material || Built.IsEmpty()) return;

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

    TerrainMaterial = Material;
    InstallChunks(MoveTemp(Built));
    Buildings.Sync(*Actor, Material, HomeCenter);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven home ready: radius=%.0fm chunks=%d"), Terrain->Radius(), Chunks.Num());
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

void SGHPlanetView::InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built)
{
    // 同一帧内更新小块网格和碰撞，下一次射线和角色落地都使用新表面。
    for (auto& Chunk : Built)
    {
        auto* Surface = Chunks.FindRef(Chunk.Key).Get();
        if (!Chunk.Mesh.TriangleCount())
        {
            if (Surface) Surface->DestroyComponent();
            Chunks.Remove(Chunk.Key);
            continue;
        }
        if (!Surface)
        {
            Surface = NewObject<UDynamicMeshComponent>(Camera.Get());
            Surface->ComponentTags.Add(TEXT("HomeSurface"));
            Surface->SetCollisionObjectType(ECC_WorldStatic);
            Surface->SetWorldLocation(HomeCenter);
            Surface->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
            Surface->SetMaterial(0, TerrainMaterial.Get());
            Surface->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Surface->SetCollisionResponseToAllChannels(ECR_Block);
            Surface->bUseAsyncCooking = false;
            Surface->SetComplexAsSimpleCollisionEnabled(true, false);
            Chunks.Add(Chunk.Key, Surface);
        }
        Surface->SetMesh(MoveTemp(Chunk.Mesh));
        if (!Surface->IsRegistered()) Surface->RegisterComponent();
    }

    // 先替换旧地表碰撞，再激活失去支撑的刚体，以免与原岩层相互穿透。
    for (const auto& Actor : Rocks)
    {
        if (!Actor.IsValid()) continue;
        auto* Body = CastChecked<UPrimitiveComponent>(Actor->GetRootComponent());
        for (const auto& Chunk : Built)
        {
            constexpr double Size = GH::Planet::FHomeTerrain::ChunkSize * 100;
            const FVector Min = HomeCenter + FVector(Chunk.Key) * Size;
            if (Body->Bounds.GetBox().ExpandBy(10).Intersect(FBox(Min, Min + FVector(Size))))
            {
                Body->WakeAllRigidBodies();
                break;
            }
        }
    }
    const auto& Fallen = Terrain->Rocks();
    while (Rocks.Num() < Fallen.Num())
    {
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags |= RF_Transient;
        auto* Actor = Camera->GetWorld()->SpawnActor<AGHFallenRock>(Spawn);
        if (!Actor) break;
        auto* Shape = NewObject<UDynamicMeshComponent>(Actor);
        Shape->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Shape->SetMaterial(0, TerrainMaterial.Get());
        Shape->bUseAsyncCooking = false;
        UE::Geometry::FDynamicMesh3 Mesh;
        FKAggregateGeom Collision;
        const auto& Rock = Fallen[Rocks.Num()];
        GH::Planet::BuildRock(*Rock, Terrain->Radius(), Mesh, Collision);
        Shape->SetMesh(MoveTemp(Mesh));
        Shape->SetSimpleCollisionShapes(Collision, true);
        Actor->Start(*Shape, Rock, HomeCenter);
        Rocks.Add(Actor);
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
    if (!Chunks.IsEmpty() && Camera->GetWorld()->LineTraceSingleByChannel(Hit,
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
    return IsMouseLook() ? FVector2D(Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f)) : LastPoint;
}

FReply SGHPlanetView::MouseLook(bool bEnable)
{
    bDragging = bPressed = false;
    auto Reply = FReply::Handled().SetUserFocus(SharedThis(this));
    if (!bEnable) return Reply.ReleaseMouseCapture().ReleaseMouseLock();
    // 后台自动化仅在 Slate 内捕获，避免锁定开发者的系统光标。
    if (FApp::IsUnattended()) return Reply.CaptureMouse(SharedThis(this));
    return Reply.UseHighPrecisionMouseMovement(SharedThis(this)).LockMouseToWidget(SharedThis(this));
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
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton) return MouseLook(!IsMouseLook());
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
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
    if (bWalking && Mouse.GetEffectingButton() == EKeys::RightMouseButton) return FReply::Handled();
    if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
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
    if (!Player.IsValid() || Chunks.IsEmpty() || !Camera.IsValid()) return FReply::Handled();
    if (!Walker.IsValid())
    {
        PreviousPawn = Player->GetPawn();
        Walker = AGHPlanetCharacter::Land(*Player.Get(), HomeCenter, Terrain->Radius() * 100);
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
    bRemoving = false;
    Buildings.HidePreview();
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
    bRemoving = false;
    Turns = 0;
    PreviewRadius = 0;
    Buildings.HidePreview();
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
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
    if (Key == EKeys::B && !Event.IsRepeat()) return ToggleBuilding();
    if (bBuilding && Key == EKeys::R)
    {
        if (!Event.IsRepeat()) Turns = (Turns + 1) % 24;
        return FReply::Handled();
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

void SGHPlanetView::AimBuilding(FVector Eye, FVector Aim, bool bApply)
{
    using namespace GH::Building;
    FPiece Plan;
    const auto Result = bRemoving ? Walker->Dismantle(Eye, Aim, Plan, bApply)
                                  : Walker->Build(Eye, Aim, Part, Turns, Plan, bApply);
    if (Result == EPlacement::Ready && bApply)
    {
        Buildings.Sync(*Camera.Get(), TerrainMaterial.Get(), HomeCenter);
        Walker->GetCharacterMovement()->bForceNextFloorCheck = true;
        return;
    }
    switch (Result)
    {
    case EPlacement::Miss:
        if (bRemoving) BrushHint = LOCTEXT("SelectRemoval","瞄准建筑构件或倒塌残件");
        return;
    case EPlacement::Overload: BrushHint = LOCTEXT("Overload","承重不足，请先加装立柱或横梁"); break;
    case EPlacement::TooFar: BrushHint = LOCTEXT("BuildFar","请靠近目标，建造距离为 12 米"); return;
    case EPlacement::Blocked: BrushHint = LOCTEXT("BuildBlocked","前方有遮挡，请调整位置"); return;
    case EPlacement::NeedFloor: BrushHint = LOCTEXT("NeedFloor","请瞄准已有地基或构件"); return;
    case EPlacement::NeedSupport:
        BrushHint = Part == EPart::Roof ? LOCTEXT("NeedTop","请先放置立柱或横梁") : LOCTEXT("NeedBeam","此边需要墙壁或立柱");
        break;
    case EPlacement::Uneven: BrushHint = LOCTEXT("Uneven","请在平坦、四角有支撑的地面放置地基"); break;
    case EPlacement::Occupied: BrushHint = LOCTEXT("Occupied","位置被占用，请换位"); break;
    case EPlacement::Ready:
        if (bRemoving)
        {
            BrushHint = Plan.Motion ? LOCTEXT("ClearDebris","单击清理残件") : LOCTEXT("BreakLink","拆除支撑可能引发坍塌");
            break;
        }
        BrushHint = Part == EPart::Foundation ? LOCTEXT("FloorHint","地面自由放置  ·  瞄准已有地基可拼接")
            : Part == EPart::Post ? LOCTEXT("CornerHint","吸附到最近的角") : Part == EPart::Roof ?
                LOCTEXT("RoofHint","覆盖整块地基") : LOCTEXT("EdgeHint","吸附到最近的边");
        break;
    }
    if (!Plan.Floor.Equals(FTransform::Identity))
        Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, !bRemoving && Result == EPlacement::Ready);
}

void SGHPlanetView::AimBrush(FVector2D Position, bool bApply)
{
    using namespace GH::Planet;
    PreviewRadius = 0;
    BrushHint = FText::GetEmpty();
    if (bBuilding) Buildings.HidePreview();
    if (!Player.IsValid() || !Walker.IsValid() || bDragging) return;
    if (CurrentDistance > 850)
    {
        BrushHint = LOCTEXT("ReturnToWork","Home  返回角色后施工");
        return;
    }
    // 用实际游戏视口换算物理像素，兼容编辑器嵌入窗口和桌面缩放。
    auto* Client = Player->GetWorld()->GetGameViewport();
    const auto View = Client ? Client->GetGameViewportWidget() : nullptr;
    if (!View) return;
    const auto& Geo = View->GetCachedGeometry();
    if (!Geo.IsUnderLocation(Position)) return;
    FVector2D Pixels;
    Client->GetViewportSize(Pixels);
    const FVector2D Pixel = FVector2D(Geo.AbsoluteToLocal(Position)) * Pixels / FVector2D(Geo.GetLocalSize());
    FVector Eye, Aim;
    if (!Player->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim)) return;
    if (bBuilding) return AimBuilding(Eye, Aim, bApply);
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
        const double Start = FPlatformTime::Seconds();
        const auto Dirty = Walker->EditTerrain(Tool, Eye, Aim);
        if (Dirty.IsEmpty()) return;
        InstallChunks(BuildChunks(*Terrain, Dirty));
        Player->GetWorld()->GetGameState<AGHGalaxyGameState>()->RefreshFootings(HomeCenter, Dirty);
        Walker->GetCharacterMovement()->bForceNextFloorCheck = true;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven brush=%d chunks=%d rebuild=%.2fms"),
            int32(Tool), Dirty.Num(), (FPlatformTime::Seconds() - Start) * 1000);
        return;
    }
    if (Tool == ETool::Tunnel) BrushHint = LOCTEXT("Direction", "沿瞄准方向开凿 5 米");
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
    for (const auto& Actor : Rocks)
        if (Actor.IsValid()) Actor->Destroy();
    Rocks.Reset();
    if (Walker.IsValid())
    {
        ClearWalkInput();
        if (Player.IsValid() && Player->GetPawn() == Walker.Get())
        {
            if (PreviousPawn.IsValid()) Player->Possess(PreviousPawn.Get());
            else Player->UnPossess();
            Player->SetViewTarget(PreviousView.Get());
        }
        Walker->Destroy();
        Walker.Reset();
    }
    bWalking = false;
    if (Camera.IsValid())
    {
        if (Player.IsValid() && Player->GetViewTarget() == Camera.Get())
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
