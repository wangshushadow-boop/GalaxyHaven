#include "Camera/GHCamera.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHHomeTerrain.h"

namespace
{
    constexpr double OrbitClearanceM = 4.;
}

void FGHCamera::SetOrbit(FRotator Direction, double HeightM)
{
    Orbit = Direction;
    Altitude = FMath::Clamp(HeightM, OrbitClearanceM, MaxZoomMeters);
    UpdateOrbit();
}

double FGHCamera::OrbitAltitude() const
{
    // 全景维持星球在画面中的占比，近景距离仍按米计算。
    return 2.65 * Terrain->Radius();
}

TOptional<FVector> FGHCamera::OrbitEye() const
{
    if (!Active() || OnSurface()) return {};
    return Camera->GetActorLocation();
}

void FGHCamera::FocusLandmark()
{
    if (Active() && !OnSurface()) SetOrbit(Terrain->Landmarks().OrbitFocus().Rotation(), 44.);
}

void FGHCamera::ResetOrbit()
{
    if (!Camera.IsValid() || OnSurface() || Suspended()) return;
    SetOrbit(FRotator(17,-22,0), OrbitAltitude());
}

void FGHCamera::Resize(double Aspect)
{
    if (!Active() || AspectRatio == Aspect) return;
    AspectRatio = Aspect;
    if (!OnSurface()) UpdateOrbit();
}

void FGHCamera::RotateOrbit(FVector2D Delta)
{
    const double Speed = FMath::Min(.28, Altitude * .002);
    Orbit.Yaw = FRotator::NormalizeAxis(Orbit.Yaw + Delta.X * Speed);
    Orbit.Pitch = FRotator::NormalizeAxis(Orbit.Pitch + Delta.Y * Speed);
    UpdateOrbit();
}

void FGHCamera::UpdateOrbit(double ZoomDelta)
{
    if (!Camera.IsValid()) return;
    const auto Frame = GH::Planet::FrameFor(Camera->GetWorld());
    const FVector Direction = Orbit.Vector();
    const double Surface = Terrain->Radius() + Terrain->SurfaceHeight(Direction);
    double Minimum = OrbitClearanceM;
    FHitResult Hit;
    if (Camera->GetWorld()->LineTraceSingleByChannel(Hit,
        Frame.ToWorld(Direction * (Terrain->OuterRadius() + 200.)), Frame.CenterCm, ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(HomeOrbit), true, Subject.Get())))
    {
        Minimum += FMath::Max(0., Frame.ToLocal(Hit.ImpactPoint).Size() - Surface);
    }
    // 从实际高度缩放，反向第一格就能离开遮挡。仅转镜经过高处时不改变原缩放。
    double Height = FMath::Max(Altitude, Minimum);
    if (ZoomDelta != 0.)
    {
        Height = FMath::Clamp(Height * ZoomScale(ZoomDelta), Minimum, MaxZoomMeters);
        Altitude = Height;
    }
    // 接近地表时逐渐抬起视线，沿切平面看向前方山脊。
    FRotator Look(-Orbit.Pitch, Orbit.Yaw + 180, 0);
    Look.Pitch += 76 * (1 - FMath::SmoothStep(OrbitClearanceM, 38., Height));
    Camera->SetActorLocationAndRotation(Frame.ToWorld(Direction * (Surface + Height)), Look);
    // UE 用镜头基准宽高比将水平视角换算为垂直视角。竖屏时再放宽，保持短边上的星球占比。
    auto* Lens = Camera->GetCameraComponent();
    const double HalfY = .435 / FMath::Clamp(AspectRatio, UE_SMALL_NUMBER, 1.);
    Lens->SetFieldOfView(float(FMath::RadiansToDegrees(2. * FMath::Atan(HalfY * Lens->AspectRatio))));
}
