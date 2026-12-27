#include "Planet/SGHPlanetView.h"
#include "Building/SGHBlueprintPanel.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Combat/GHBeast.h"
#include "Combat/GHImpactRouter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Debug/GHDebug.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Layout/WidgetPath.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHGunRecoil.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMesh.h"

using Setting = GH::Options::EId;

namespace
{
    using GH::Planet::HomeCenter;

    double ClampElevation(const UWorld* World, double Degrees)
    {
        return FMath::Clamp(Degrees, GH::Debug::Read(World, EGHParam::PitchLow), GH::Debug::Read(World, EGHParam::PitchHigh));
    }
}

double SGHPlanetView::OrbitAltitude() const
{
    // 保持星球在全景中的画面占比，近景距离仍按米计算。
    return 2.65 * Terrain->Radius();
}

void SGHPlanetView::UpdateSceneCamera(const FGeometry& Geometry)
{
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
    Altitude = OrbitAltitude();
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
    InterruptInput(GH::Planet::EInputLoss::SwitchMode);
    bWalking = !bWalking;
    Walker->GetMesh()->SetHiddenInGame(false,true);
    if (!bWalking)
    {
        if (BlueprintActive()) Blueprints->Close();
        BuildCamera.Reset();
        const auto Orbit = (Walker->GetActorLocation() - HomeCenter).Rotation();
        Yaw = Orbit.Yaw;
        Pitch = Orbit.Pitch;
        Altitude = OrbitAltitude();
    }
    UpdateCamera();
    return SetViewCapture(bWalking && !Preferences->On(Setting::Cursor));
}

void SGHPlanetView::StartBuildCamera()
{
    if (BuildCamera.Active() || !Walker.IsValid() || !Camera.IsValid()) return;
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    const FVector Forward = Camera->GetActorForwardVector();
    BuildCamera.Heading = FVector::VectorPlaneProject(Forward,Up).GetSafeNormal(UE_SMALL_NUMBER,Heading);
    BuildCamera.Elevation = FMath::RadiansToDegrees(FMath::Asin(Forward.Dot(Up)));
}

void SGHPlanetView::PanBuildCamera(FVector2D Delta)
{
    if (!BuildCamera.Active() || !Camera.IsValid()) return;
    const double Depth = BuildFocus.Target() ?
        (BuildFocus.Target()->Point - Camera->GetActorLocation()).Dot(Camera->GetActorForwardVector()) : DefaultDistance;
    const double Fov = Camera->GetCameraComponent()->FieldOfView;
    const double Width = FMath::Max(1., double(GetTickSpaceGeometry().GetAbsoluteSize().X));
    const double PerPixel = 2. * FMath::Max(20.,Depth) * FMath::Tan(FMath::DegreesToRadians(Fov*.5)) / Width;
    BuildCamera.PendingMove += Camera->GetActorQuat().RotateVector(FVector(0., -Delta.X, Delta.Y)) * PerPixel;
}

FVector SGHPlanetView::BuildCameraPosition(double DeltaSeconds, FVector Up, const FQuat& Look)
{
    const auto Area = Walker->Construction().GetBuildArea();
    const FVector Eye = Camera->GetActorLocation();
    const FVector Current = Area.Clamp(Eye);
    // 缩小施工范围或从远景进入时，从球心探到新边界，防止直接把眼位放进山体。
    const bool bOutside = !Eye.Equals(Current);
    if (bOutside) BuildCamera.ZoomTravel = FVector::ZeroVector;
    FVector Move = BuildCamera.PendingMove;
    BuildCamera.PendingMove = FVector::ZeroVector;
    if (IsBuildFlying())
    {
        const auto Axis = [this](FKey Positive,FKey Negative)
        {
            return int32(InputBindings.IsDown(Positive)) - int32(InputBindings.IsDown(Negative));
        };
        const FVector Direction = Look.GetForwardVector() * Axis(EKeys::W,EKeys::S) +
            Look.GetRightVector() * Axis(EKeys::D,EKeys::A) + Up * Axis(EKeys::E,EKeys::Q);
        if (!Direction.IsNearlyZero())
        {
            CameraDrag->bMoved = true;
            const double Speed = InputBindings.IsDown(EKeys::LeftShift) ? 1200. : 400.;
            Move += Direction.GetClampedToMaxSize(1.) * Speed * DeltaSeconds;
        }
    }
    // 普通滚轮平滑推拉，右键飞行时立即响应，松手不再滑行。
    const double Alpha = IsBuildFlying() || !Preferences->On(Setting::Smooth) || BuildCamera.ZoomTravel.IsNearlyZero(.01)
        ? 1. : 1. - FMath::Exp(-Preferences->Get(Setting::Follow) * DeltaSeconds);
    Move += BuildCamera.ZoomTravel * Alpha;
    BuildCamera.ZoomTravel *= 1. - Alpha;
    // 飞行、推拉和平移共用球面投影。越界只限制径向距离，斜向输入仍可沿边界滑行。
    const FVector Start = bOutside ? Area.Center : Current;
    const FVector Goal = Area.Clamp(Current + Move);
    if (Start.Equals(Goal)) return Goal;
    const auto Probe = FCollisionShape::MakeSphere(float(GH::Debug::Read(Walker->GetWorld(),EGHParam::CameraProbe)));
    FHitResult Hit;
    const auto Blocked = [&](FVector From, FVector To)
    {
        return Camera->GetWorld()->SweepSingleByObjectType(Hit,From,To,FQuat::Identity,
            FCollisionObjectQueryParams(ECC_WorldStatic),Probe);
    };
    if (!Blocked(Start,Goal)) return Goal;
    BuildCamera.ZoomTravel = FVector::ZeroVector;
    const FVector Stop = FMath::Lerp(Start,Goal,Hit.Time);
    if (bOutside) return Stop;
    // 一次贴地滑动即可。第二次命中时停在接触点。
    const FVector Slide = Area.Clamp(Stop + FVector::VectorPlaneProject(Goal - Stop,Hit.Normal));
    return !Stop.Equals(Slide) && Blocked(Stop,Slide) ? FMath::Lerp(Stop,Slide,Hit.Time) : Slide;
}

FReply SGHPlanetView::ZoomCamera(double Delta)
{
    constexpr double MaxZoomMeters = 60000;
    const double Scale = FMath::Pow(Preferences->Get(Setting::Zoom), Delta);
    // 步行只修改跟随目标距离（厘米），全景直接更新轨道高度（米）和镜头。
    if (bWalking && BuildCamera.Active() && Camera.IsValid() && Walker.IsValid())
    {
        const FVector Eye = Camera->GetActorLocation();
        const FVector Forward = Camera->GetActorForwardVector();
        const FVector ToPoint = BuildFocus.Target() ? BuildFocus.Target()->Point - Eye - BuildCamera.ZoomTravel : FVector::ZeroVector;
        if (IsBuildFlying() || ToPoint.Dot(Forward) <= 0.)
            BuildCamera.PendingMove += Forward * (DefaultDistance * (1. - Scale));
        else
        {
            const double Distance = ToPoint.Size();
            const FVector Goal = BuildFocus.Target()->Point - ToPoint.GetSafeNormal() * FMath::Max(20.,Distance * Scale);
            BuildCamera.ZoomTravel = Walker->Construction().GetBuildArea().Clamp(Goal) - Eye;
        }
    }
    else if (bWalking)
        CameraDistance = FMath::Clamp(CameraDistance * Scale, 5., MaxZoomMeters * 100);
    else
    {
        Altitude = FMath::Clamp(Altitude * Scale, .05, MaxZoomMeters);
        UpdateCamera();
    }
    return FReply::Handled();
}

void SGHPlanetView::RotateView(FVector2D Delta)
{
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    const auto* World = Walker->GetWorld();
    if (Preferences->On(Setting::InvertX)) Delta.X=-Delta.X;
    if (Preferences->On(Setting::InvertY)) Delta.Y=-Delta.Y;
    const double Sensitivity = Preferences->Get(Setting::Sensitivity) *
        (bAiming ? Preferences->Get(Setting::AimSensitivity) : 1.);
    FVector& Direction = BuildCamera.Active() ? BuildCamera.Heading : Heading;
    double& Tilt = BuildCamera.Active() ? BuildCamera.Elevation : Elevation;
    if (BuildCamera.Active() || !LockedTarget.IsValid())
        Direction = Direction.RotateAngleAxis(FMath::RadiansToDegrees(Delta.X * .006 * Sensitivity), Up);
    // 施工时远处的落点对俯角更敏感，浅俯角放慢微调，近处加快向前推的响应。
    double PitchScale = Preferences->Get(Setting::Vertical);
    if (!BuildCamera.Active() && IsMouseLook() && (Modes.Building() || HasTerrainTool()) && CurrentDistance <= NearCameraCm)
    {
        const double Down = -Elevation;
        const double Fine = FMath::SmoothStep(0.,7.,Down) * (1. - FMath::SmoothStep(10.,21.,Down));
        PitchScale *= 1. - .65*Fine + .35*FMath::SmoothStep(21.,36.,Down);
    }
    const double Requested = Tilt - FMath::RadiansToDegrees(Delta.Y * .005 * Sensitivity * PitchScale);
    Tilt = BuildCamera.Active() ? FMath::Clamp(Requested,-89.,89.) : ClampElevation(World,Requested);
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
    Elevation = ClampElevation(Walker->GetWorld(), Elevation);

    // 对数空间阻尼使从近景到整星的滚轮响应一致。焦点按行星半径从角色过渡到球心。
    const auto SmoothZoom = [this,DeltaSeconds](double Current, double Goal)
    {
        const double LogDelta = FMath::Loge(Goal/Current);
        return !Preferences->On(Setting::Smooth) || FMath::Abs(LogDelta) < .0001 ? Goal :
            Current * FMath::Exp(LogDelta * (1 - FMath::Exp(-Preferences->Get(Setting::Follow) * DeltaSeconds)));
    };
    CurrentDistance = SmoothZoom(CurrentDistance, CameraDistance);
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
    const auto SetEye = [&](FVector Eye, FQuat Rotation, bool bClose)
    {
        Camera->SetActorLocationAndRotation(Eye,Rotation);
        Camera->GetCameraComponent()->SetFieldOfView(float(FMath::Max(1.,Preferences->Get(Setting::Fov) - Tune(EGHParam::AimFov)*AimAlpha)));
        if (Walker->GetMesh()->bHiddenInGame != bClose) Walker->GetMesh()->SetHiddenInGame(bClose,true);
    };
    if (BuildCamera.Active())
    {
        BuildCamera.Heading = Transport.RotateVector(BuildCamera.Heading).GetSafeNormal();
        const FQuat Look = FRotationMatrix::MakeFromXZ(BuildCamera.Heading,Up).ToQuat() *
            FRotator(BuildCamera.Elevation,0,0).Quaternion();
        const FVector Eye = BuildCameraPosition(DeltaSeconds,Up,Look);
        return SetEye(Eye,Look,FMath::PointDistToSegment(Eye, Walker->GetActorLocation(), Target) <= 75.);
    }
    const FQuat Frame = FRotationMatrix::MakeFromXZ(Heading, Up).ToQuat();
    const FQuat Look = Frame * FRotator(Elevation,0,0).Quaternion();
    // 施工机位只随环视生效，退出后恢复普通机位，仍可用鼠标选点。
    double Lift = 0.;
    if (UsesLookCamera() && (Modes.Building() || HasTerrainTool()))
    {
        // 常用俯角下维持稳定的等效肩高，避免抬头时相机同时下沉、落点在坡上几乎不动。
        // 沿镜头上方偏移，贴身、仰视和俯视脚下时平滑收回。
        const double Down = -Look.GetForwardVector().Dot(Up);
        Lift = Tune(EGHParam::WorkLift) * FMath::SmoothStep(-.45,.35,Down) * Look.GetUpVector().Dot(Up) *
            FMath::SmoothStep(110.,360.,Distance);
    }
    const FVector Pivot = FMath::Lerp(Target + Look.GetRightVector()*Shoulder + Look.GetUpVector()*Lift,HomeCenter,Focus);
    FVector Desired = Pivot - Look.GetForwardVector()*Distance;
    FVector Origin = Target;
    const bool bWork = UsingBuildView();
    if (bWork)
    {
        // 刚进入施工、还未接管自由相机时，跟随机位也不能越过施工边界。
        const auto Area = Walker->Construction().GetBuildArea();
        Desired = Area.Clamp(Desired);
        if (!Area.Contains(Origin)) Origin = Area.Center;
    }
    // 近景探测整条斜向镜头臂，包括肩侧偏移。遇墙立即拉近，离开后平滑恢复。
    double Limit = 1.;
    const bool bProbe = bWork || CurrentDistance <= NearCameraCm;
    if (bProbe)
    {
        FHitResult Hit;
        if (Camera->GetWorld()->SweepSingleByChannel(Hit,Origin,Desired,FQuat::Identity,ECC_Visibility,
            FCollisionShape::MakeSphere(float(Tune(EGHParam::CameraProbe))),FCollisionQueryParams(SCENE_QUERY_STAT(ExplorerCamera),false,Walker.Get())))
            Limit = Hit.Time;
    }
    ArmFraction = !bProbe ? 1. :
        FMath::Min(Limit,FMath::FInterpTo(ArmFraction,1.,DeltaSeconds,Tune(EGHParam::CameraRecover)));
    const FVector CameraPoint = FMath::Lerp(Origin,Desired,ArmFraction);
    // 每次实际开枪就抬镜，包括未命中。只偏转本帧视线，不累加到鼠标俯仰或相机臂。
    double Kick = 0.;
    if (IsMouseLook() && HasKeyboardFocus() && !Modes.Building())
    {
        Kick = GH::Planet::GunRecoil(*Walker).CameraDeg * (1. - .35*AimAlpha) * Preferences->Get(Setting::Shake);
        if (Kick > 0.)
            if (const auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>()) Kick *= FX->ComfortScale();
    }
    const bool bClose = bWork ? FMath::PointDistToSegment(CameraPoint,Walker->GetActorLocation(),Target) <= 75. :
        ArmFraction * Distance <= 75.;
    SetEye(CameraPoint,Look * FRotator(Kick,0.,0.).Quaternion(),bClose);
}
