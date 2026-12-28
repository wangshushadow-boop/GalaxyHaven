#include "Camera/GHCamera.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Settings/GHPlayerSettings.h"

using Setting = GH::Options::EId;

namespace
{
    using GH::Planet::HomeCenter;

    double ClampElevation(const UWorld* World, double Degrees)
    {
        return FMath::Clamp(Degrees, GH::Debug::Read(World, EGHParam::PitchLow), GH::Debug::Read(World, EGHParam::PitchHigh));
    }
}

void FGHCamera::Land(AActor& Walker)
{
    bPendingLanding = false;
    Mode = EMode::Follow;
    if (Subject.Get() == &Walker) return;
    Subject = &Walker;
    Heading = Walker.GetActorForwardVector();
    PreviousUp = Walker.GetActorUpVector();
}

void FGHCamera::FramePlanet()
{
    ClearEffects();
    bFramePlanet = true;
    UpdatePlanetDistance();
}

void FGHCamera::UpdatePlanetDistance()
{
    // UE 固定垂直视角，按短边能容纳球体的最小距离留出余量。
    const double HalfFov = FMath::DegreesToRadians(Preferences->Get(Setting::Fov)*.5);
    const double HalfSpan = FMath::Tan(HalfFov) / Camera->GetCameraComponent()->AspectRatio * FMath::Clamp(AspectRatio,.01,1.);
    const double Meters = FMath::Max(4.5*Terrain->Radius(), Terrain->OuterRadius()*FMath::Sqrt(1. + 1./FMath::Square(HalfSpan)));
    TargetDistance = FMath::Min(Meters, MaxZoomMeters) * 100.;
}

void FGHCamera::ResetFollow()
{
    bFramePlanet = false;
    bZoomBlocked = false;
    TargetDistance = DefaultDistance;
    Elevation = DefaultElevation;
}

void FGHCamera::ZoomFollow(double Delta)
{
    // 贴墙时从眼前的距离拉近，保留同一帧已输入的缩放量。未主动拉近时仍可自动回位。
    constexpr double MinDistance = 5.;
    if (Delta > 0. && bZoomBlocked && !bFramePlanet)
    {
        CurrentDistance = FMath::Max(MinDistance,CurrentDistance * ArmFraction);
        TargetDistance = FMath::Min(TargetDistance,CurrentDistance);
        ShoulderFraction *= ArmFraction;
        ArmFraction = 1.;
        bZoomBlocked = false;
    }
    bFramePlanet = false;
    TargetDistance = FMath::Clamp(TargetDistance * ZoomScale(Delta), MinDistance, MaxZoomMeters * 100);
}

void FGHCamera::Rotate(FVector2D Delta, FVector Up, bool bAiming, bool bLocked, bool bWork)
{
    if (!Active()) return;
    if (!OnSurface()) return RotateOrbit(Delta);
    const auto* World = Camera->GetWorld();
    if (Preferences->On(Setting::InvertX)) Delta.X=-Delta.X;
    if (Preferences->On(Setting::InvertY)) Delta.Y=-Delta.Y;
    const double Sensitivity = Preferences->Get(Setting::Sensitivity) *
        (bAiming ? Preferences->Get(Setting::AimSensitivity) : 1.);
    if (!bLocked)
        Heading = Heading.RotateAngleAxis(FMath::RadiansToDegrees(Delta.X * .006 * Sensitivity), Up);
    // 地形工具瞄准远处时放慢俯角微调，近处加快向前推的响应。
    double PitchScale = Preferences->Get(Setting::Vertical);
    if (bWork && NearView())
    {
        const double Down = -Elevation;
        const double Fine = FMath::SmoothStep(0.,7.,Down) * (1. - FMath::SmoothStep(10.,21.,Down));
        PitchScale *= 1. - .65*Fine + .35*FMath::SmoothStep(21.,36.,Down);
    }
    Elevation = ClampElevation(World,Elevation - FMath::RadiansToDegrees(Delta.Y * .005 * Sensitivity * PitchScale));
}

void FGHCamera::AlignToGravity(FVector Up)
{
    // 先沿球面平移朝向，再由角色计算本帧移动与锁定方向。
    const auto Transport = FQuat::FindBetweenNormals(PreviousUp,Up);
    Heading = FVector::VectorPlaneProject(Transport.RotateVector(Heading),Up).GetSafeNormal();
    PreviousUp = Up;
}

void FGHCamera::Follow(const AActor& Walker, const FFollowInput& Input, double DeltaSeconds)
{
    SyncFacing(Input.Facing);
    const FVector Up = PreviousUp;
    const auto Tune = [&Walker](EGHParam Id) { return GH::Debug::Read(Walker.GetWorld(), Id); };
    Elevation = ClampElevation(Walker.GetWorld(), Elevation);

    // 对数空间阻尼使从近景到整星的滚轮响应一致。焦点按行星半径从角色过渡到球心。
    const auto SmoothZoom = [this,DeltaSeconds](double Current, double Goal)
    {
        const double LogDelta = FMath::Loge(Goal/Current);
        return !Preferences->On(Setting::Smooth) || FMath::Abs(LogDelta) < .0001 ? Goal :
            Current * FMath::Exp(LogDelta * (1 - FMath::Exp(-Preferences->Get(Setting::Follow) * DeltaSeconds)));
    };
    if (bFramePlanet) UpdatePlanetDistance();
    CurrentDistance = SmoothZoom(CurrentDistance, TargetDistance);
    const double AimSpeed = Tune(EGHParam::AimInterp);
    AimAlpha = FMath::FInterpTo(AimAlpha,Input.bAiming && CanAim() ? 1. : 0.,DeltaSeconds,AimSpeed);

    // 环视时持弓或枪切到右肩上方，给弓身和拉弦肘留出空间。贴身视角逐渐收回偏移。
    // 肩位和高度与右键变焦分开，瞄准时只沿原视线推近，避免近处目标横移。
    const double RangedView = Input.bRangedView ? FMath::SmoothStep(100.,230.,CurrentDistance) : 0.;
    RangedAlpha = FMath::FInterpTo(RangedAlpha,RangedView,DeltaSeconds,AimSpeed);
    const double AimDistance = Tune(EGHParam::CameraArm) + 40.*RangedAlpha;
    const double Distance = FMath::Lerp(CurrentDistance,FMath::Min(CurrentDistance,AimDistance),AimAlpha);
    const double Shoulder = Tune(EGHParam::Shoulder)*(1. + .6*RangedAlpha) * FMath::SmoothStep(75.,150.,Distance);
    const double Height = Tune(EGHParam::CameraHeight) + 18.*RangedAlpha;
    const FVector Target = Walker.GetActorLocation() + Up*Height;
    if (Input.LockPoint)
    {
        // 人物直接朝向目标，镜头沿地表最短转角跟进。远程武器补偿右肩偏移，俯仰由鼠标控制。
        double Turn = FMath::Atan2(Input.Facing.Dot(Up.Cross(Heading)),Input.Facing.Dot(Heading));
        if (Input.bOffsetLock)
        {
            const FVector Delta = FVector::VectorPlaneProject(*Input.LockPoint-Target,Up);
            Turn -= FMath::Asin(FMath::Clamp(Shoulder/FMath::Max(1.,Delta.Size()),-.8,.8));
        }
        Turn = FMath::UnwindRadians(Turn) * (1. - FMath::Exp(-AimSpeed*DeltaSeconds));
        Heading = FQuat(Up,Turn).RotateVector(Heading);
    }
    const FQuat Frame = FRotationMatrix::MakeFromXZ(Heading, Up).ToQuat();
    // 臂长、焦点和碰撞共用瞄准后的距离。整星过渡前逐渐消除仰角，避免从星球内部穿过。
    const double Scale = FMath::Max(1., Terrain->Radius()/30.);
    const double Start = 3500.*Scale;
    const double Focus = FMath::SmoothStep(Start,12500.*Scale,Distance);
    const double Level = FMath::SmoothStep(NearCameraCm,Start,Distance);
    const double Pitch = FMath::Lerp(Elevation,FMath::Min(Elevation,DefaultElevation),Level);
    FQuat Look = Frame * FRotator(Pitch,0,0).Quaternion();
    double Lift = 0.;
    if (Input.bWorkLift)
    {
        // 常用俯角下维持稳定的等效肩高，避免抬头时相机同时下沉、落点在坡上几乎不动。
        // 沿镜头上方偏移，贴身、仰视和俯视脚下时平滑收回。
        const double Down = -Look.GetForwardVector().Dot(Up);
        Lift = Tune(EGHParam::WorkLift) * FMath::SmoothStep(-.45,.35,Down) * Look.GetUpVector().Dot(Up) *
            FMath::SmoothStep(110.,360.,Distance);
    }
    const double RecoverSpeed = Tune(EGHParam::CameraRecover);
    ShoulderFraction = FMath::FInterpTo(ShoulderFraction,1.,DeltaSeconds,RecoverSpeed);
    const FVector Side = Look.GetRightVector()*Shoulder;
    const FVector Pivot = Target + Side*ShoulderFraction + Look.GetUpVector()*Lift;
    FVector Desired = Pivot - Look.GetForwardVector()*Distance;
    // 沿跟随方向做扫掠，避免把转向球心后的星球本身当作遮挡。往返时按同一权重释放碰撞。
    const bool bFollowZoom = Focus == 0. && !Input.bAiming && AimAlpha < UE_KINDA_SMALL_NUMBER;
    double Limit = 1.;
    if (Focus < 1.)
    {
        const auto Probe = FCollisionShape::MakeSphere(float(Tune(EGHParam::CameraProbe)));
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(ExplorerCamera),false,&Walker);
        FHitResult Hit;
        const auto Sweep = [&](FVector Eye)
        {
            return Camera->GetWorld()->SweepSingleByChannel(Hit,Target,Eye,FQuat::Identity,ECC_Visibility,Probe,Query)
                ? double(Hit.Time) : 1.;
        };
        Limit = Sweep(Desired);
        // 肩位擦到墙边或梁侧时，计算沿横向退到接触平面所需的距离。
        // 正面遮挡无法靠收肩避开，仍按原路径收近镜头。
        const double IntoWall = -Side.Dot(Hit.Normal);
        if (Limit < 1. && bFollowZoom && !Input.LockPoint && !Hit.bStartPenetrating && IntoWall > UE_KINDA_SMALL_NUMBER)
        {
            const double Pull = (Hit.Location-Desired).Dot(Hit.Normal)/IntoWall;
            if (Pull > 0. && Pull <= ShoulderFraction)
            {
                const FVector Eye = Desired - Side*Pull;
                const double Clear = Sweep(Eye);
                if (Clear > Limit)
                {
                    ShoulderFraction -= Pull;
                    Desired = Eye;
                    Limit = Clear;
                }
            }
        }
        Limit = FMath::Lerp(Limit,1.,Focus);
    }
    const double Recovery = FMath::FInterpTo(ArmFraction,1.,DeltaSeconds,RecoverSpeed);
    ArmFraction = FMath::Min(Limit,FMath::Max(Recovery,Focus));
    bZoomBlocked = bFollowZoom && ArmFraction < 1.;
    if (Focus > 0.)
    {
        // 遮挡压短镜头臂时延后恢复仰角，以免眼位穿入地表。
        Look = Frame * FRotator(FMath::Lerp(Pitch,Elevation,Focus * ArmFraction),0,0).Quaternion();
        Desired = FMath::Lerp(Pivot,HomeCenter,Focus) - Look.GetForwardVector()*Distance;
    }
    Camera->SetActorLocationAndRotation(FMath::Lerp(Target,Desired,ArmFraction),Look);
    Camera->GetCameraComponent()->SetFieldOfView(float(FMath::Max(1.,Preferences->Get(Setting::Fov) - Tune(EGHParam::AimFov)*AimAlpha)));
    UpdateEffects(Input,ArmFraction * Distance <= 75.);
}
