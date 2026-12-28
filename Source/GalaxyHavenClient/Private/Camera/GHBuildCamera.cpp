#include "Camera/GHCamera.h"
#include "Camera/CameraActor.h"
#include "Camera/GHCameraProjection.h"
#include "Building/GHHomeBuilding.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Settings/GHPlayerSettings.h"

using Setting = GH::Options::EId;

void FGHCameraControls::BeginDrag(bool bPan, bool bLook, double Threshold)
{
    Mode = bPan ? EMode::Pan : EMode::Fly;
    Drag = {bLook, false, FVector2D::ZeroVector, FMath::Square(Threshold), FPlatformTime::Seconds()};
}

bool FGHCameraControls::MoveDrag(FVector2D& Delta)
{
    if (!IsBuildDrag() || Delta.IsNearlyZero()) return false;
    if (Drag.bMoved) return true;
    Drag.Travel += Delta;
    if (Drag.Travel.SizeSquared() <= Drag.ThresholdSquared) return false;
    Drag.bMoved = true;
    Delta = Drag.Travel;
    return true;
}

FGHCamera::FDragResult FGHCamera::EndBuildDrag()
{
    const auto& Drag = Controls.Drag;
    const bool bDetach = Building() && Controls.IsFlying() &&
        (Drag.bMoved || FPlatformTime::Seconds() - Drag.PressedAt >= .25);
    if (bDetach) Mode = EMode::Detached;
    // 自由光标取样时仍持有捕获，等宿主取样后再释放。
    if (Drag.bLook || bDetach) Controls.Reset();
    else Controls.Orbit();
    return {Drag.bLook, Drag.bMoved, bDetach};
}

bool FGHCamera::InBuildArea(const GH::Building::FBuildArea& Area) const
{
    return Camera.IsValid() && Area.Contains(Camera->GetActorLocation());
}

void FGHCamera::ResetBuild(bool bKeepDetached)
{
    if (!Building()) return;
    if (bKeepDetached && Detached())
    {
        Build.PendingMove = Build.ZoomTravel = FVector::ZeroVector;
        return;
    }
    Mode = EMode::Follow;
    Build = {};
}

void FGHCamera::StartBuild(FVector Up)
{
    if (Controls.IsFlying()) Build.ZoomTravel = FVector::ZeroVector;
    if (Mode != EMode::Follow || !Active()) return;
    Mode = EMode::Build;
    const FVector Forward = Camera->GetActorForwardVector();
    Build.Heading = FVector::VectorPlaneProject(Forward,Up).GetSafeNormal(UE_SMALL_NUMBER,Heading);
    Build.Elevation = FMath::RadiansToDegrees(FMath::Asin(Forward.Dot(Up)));
}

void FGHCamera::PanBuild(FVector2D Delta, const FVector* Point)
{
    if (!Building()) return;
    const auto View = Projection();
    if (!View || View.AbsolutePixelsPerDepth() <= 0.) return;
    const double Depth = Point ? View.Depth(*Point) : DefaultDistance;
    const double PerPixel = FMath::Max(20., Depth) / View.AbsolutePixelsPerDepth();
    Build.PendingMove += (-Delta.X * View.Right + Delta.Y * View.Up) * PerPixel;
}

FVector FGHCamera::BuildPosition(const FFollowInput& Input,
    double DeltaSeconds, const FQuat& Look)
{
    const auto& Area = *Input.Area;
    const FVector Eye = Camera->GetActorLocation();
    const FVector Current = Area.Clamp(Eye);
    // 缩小施工范围或从远景进入时，从球心探到新边界，防止直接把眼位放进山体。
    const bool bOutside = !Eye.Equals(Current);
    if (bOutside) Build.ZoomTravel = FVector::ZeroVector;
    FVector Move = Build.PendingMove;
    Build.PendingMove = FVector::ZeroVector;
    if (Controls.IsFlying())
    {
        if (!Input.Flight.IsZero()) Controls.MarkMoved();
        const FVector Direction = Look.GetForwardVector() * Input.Flight.X +
            Look.GetRightVector() * Input.Flight.Y + PreviousUp * Input.Flight.Z;
        Move += Direction.GetClampedToMaxSize(1.) * (Input.bFastFlight ? 1200. : 400.) * DeltaSeconds;
    }
    // 普通滚轮平滑推拉，右键飞行时立即响应，松手不再滑行。
    const double Alpha = Controls.IsFlying() || !Preferences->On(Setting::Smooth) || Build.ZoomTravel.IsNearlyZero(.01)
        ? 1. : 1. - FMath::Exp(-Preferences->Get(Setting::Follow) * DeltaSeconds);
    Move += Build.ZoomTravel * Alpha;
    Build.ZoomTravel *= 1. - Alpha;
    // 飞行、推拉和平移共用球面投影。越界只限制径向距离，斜向输入仍可沿边界滑行。
    const FVector Start = bOutside ? Area.Center : Current;
    const FVector Goal = Area.Clamp(Current + Move);
    if (Start.Equals(Goal)) return Goal;
    const auto Probe = FCollisionShape::MakeSphere(float(GH::Debug::Read(Camera->GetWorld(),EGHParam::CameraProbe)));
    FHitResult Hit;
    const auto Blocked = [&](FVector From, FVector To)
    {
        return Camera->GetWorld()->SweepSingleByObjectType(Hit,From,To,FQuat::Identity,
            FCollisionObjectQueryParams(ECC_WorldStatic),Probe);
    };
    if (!Blocked(Start,Goal)) return Goal;
    Build.ZoomTravel = FVector::ZeroVector;
    const FVector Stop = FMath::Lerp(Start,Goal,Hit.Time);
    if (bOutside) return Stop;
    // 一次贴地滑动即可。第二次命中时停在接触点。
    const FVector Slide = Area.Clamp(Stop + FVector::VectorPlaneProject(Goal - Stop,Hit.Normal));
    return !Stop.Equals(Slide) && Blocked(Stop,Slide) ? FMath::Lerp(Stop,Slide,Hit.Time) : Slide;
}

void FGHCamera::ZoomBuild(const GH::Building::FBuildArea& Area, double Delta, const FVector* Point)
{
    const double Scale = ZoomScale(Delta);
    const FVector Eye = Camera->GetActorLocation();
    const FVector Forward = Camera->GetActorForwardVector();
    const FVector ToPoint = Point ? *Point - Eye - Build.ZoomTravel : FVector::ZeroVector;
    if (Controls.IsFlying() || ToPoint.Dot(Forward) <= 0.)
        Build.PendingMove += Forward * (DefaultDistance * (1. - Scale));
    else
    {
        const double Distance = ToPoint.Size();
        const FVector Goal = *Point - ToPoint.GetSafeNormal() * FMath::Max(20.,Distance * Scale);
        Build.ZoomTravel = Area.Clamp(Goal) - Eye;
    }
}
