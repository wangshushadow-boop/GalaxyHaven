#pragma once

#include "CoreMinimal.h"
#include "Camera/GHCameraControls.h"

class AActor;
class ACameraActor;
class APlayerCameraManager;
class APlayerController;
class UGHPlayerSettings;
class FGHCameraEffects;
struct FGHCameraProjection;
struct FGeometry;
namespace GH::Planet { class FHomeTerrain; }

// 每个本地视图持有一份，场景工具通过 Projection 读取当前视角。
class FGHCamera
{
public:
    // 近景交互距离由瞄准与地表取点共用，不限制跟随镜头的碰撞探测。
    static constexpr double NearCameraCm = 850.;
    struct FFollowInput
    {
        bool bAiming = false;
        bool bRangedView = false;
        bool bWorkLift = false;
        bool bOffsetLock = false;
        bool bCombatView = false;
        bool bBowHeld = false;
        double RecoilDegrees = 0.;
        TOptional<FVector> LockPoint;
        FVector Facing = FVector::ForwardVector;
    };

    AActor* Open(APlayerController& Player, const UGHPlayerSettings& Settings,
        TSharedPtr<const GH::Planet::FHomeTerrain> Surface, double Aspect);
    void Close();
    AActor* Actor() const;
    bool Active() const;
    bool Suspended() const { return Camera.IsValid() && Owner.IsValid() && !Active(); }
    enum class EOwnership { Unchanged, Suspended, Resumed, ResumeLook };
    EOwnership SyncOwnership(bool bLook);
    FGHCameraControls Controls;
    void RequestLanding(bool bLand) { bPendingLanding = bLand; }
    bool PendingLanding() const { return bPendingLanding; }
    void StopFeedback();
    void InterruptInput() { Controls.Reset(); StopFeedback(); }
    FGHCameraProjection Projection() const;
    FGHCameraProjection RenderProjection(const FGeometry& Geometry) const;

    TOptional<FVector> OrbitEye() const;
    void FocusLandmark();
    void ResetOrbit();
    enum class EMode : uint8 { Orbit, Follow };
    void SetMode(EMode Next, AActor& Walker);
    void Resize(double Aspect);

    bool OnSurface() const { return Mode != EMode::Orbit; }
    void AlignToGravity(FVector Up);
    void SyncFacing(FVector Facing) const;
    void Follow(const AActor& Walker, const FFollowInput& Input, double DeltaSeconds);
    void Rotate(FVector2D Delta, FVector Up, bool bAiming, bool bLocked, bool bWork);
    void Zoom(double Delta);
    void FramePlanet();
    void ResetFollow();
    const FVector& Forward() const { return Heading; }
    double AimWeight() const { return AimAlpha; }
    bool CanAim() const { return Mode == EMode::Follow && NearView() && TargetDistance <= NearCameraCm; }
    bool NearView() const { return CurrentDistance <= NearCameraCm; }

private:
    friend class FGHCameraEffects;
    friend class FGHTraversalTest;
    friend class FGHArrivalTest;
    friend class FGHBrushTargetTest;
    friend class FGHStockHouseFullTest;

    static bool OwnsView(const APlayerController* Player, const ACameraActor* Lens);
    void OpenEffects();
    void ClearEffects();
    void UpdateEffects(const FFollowInput& Input, bool bClose);
    void SetOrbit(FRotator Direction, double HeightM);
    void RotateOrbit(FVector2D Delta);
    void UpdateOrbit(double ZoomDelta = 0.);
    struct FFollowPose;
    void UpdateFollowState(const FFollowInput& Input, double DeltaSeconds);
    FFollowPose ResolveFollowPose(const AActor& Walker, const FFollowInput& Input, double DeltaSeconds);
    void ResolveCollision(const AActor& Walker, FFollowPose& Pose);
    void UpdatePlanetDistance();
    void ZoomFollow(double Delta);
    double ZoomScale(double Delta) const;
    double OrbitAltitude() const;

    EMode Mode = EMode::Orbit;

    TWeakObjectPtr<ACameraActor> Camera;
    TWeakObjectPtr<APlayerController> Owner;
    TWeakObjectPtr<APlayerCameraManager> Manager;
    TWeakObjectPtr<AActor> PreviousView, Subject;
    TSharedPtr<FGHCameraEffects, ESPMode::ThreadSafe> Effects;
    bool bSuspended = false;
    bool bResumeLook = false;
    bool bPendingLanding = false;
    bool bAutoManage = false;
    bool bClientView = false;
    TSharedPtr<const GH::Planet::FHomeTerrain> Terrain;
    const UGHPlayerSettings* Preferences = nullptr;

    FRotator Orbit = FRotator::ZeroRotator;
    double Altitude = 0;
    double AspectRatio = 1.6;

    static constexpr double MaxZoomMeters = 60000;
    static constexpr double DefaultDistance = 400;
    static constexpr double DefaultElevation = -10;
    FVector Heading = FVector::ForwardVector;
    FVector PreviousUp = FVector::UpVector;
    double Elevation = DefaultElevation;
    bool bFramePlanet = false;
    double TargetDistance = DefaultDistance;
    double CurrentDistance = DefaultDistance;
    double AimAlpha = 0;
    double RangedAlpha = 0;
    double ArmFraction = 1;
    double ShoulderFraction = 1;
    bool bZoomBlocked = false;
};
