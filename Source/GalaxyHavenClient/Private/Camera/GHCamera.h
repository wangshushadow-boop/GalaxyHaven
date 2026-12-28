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
namespace GH::Building { struct FBuildArea; }
namespace GH::Planet { class FHomeTerrain; }

// 每个本地视图持有一份。输入层决定何时推进，拖建锁定时保留上一帧的真实眼位。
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
        const GH::Building::FBuildArea* Area = nullptr;
        FVector Flight = FVector::ZeroVector; // 前、右、当地上方
        bool bFastFlight = false;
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
    FGHCameraProjection Projection(const FGeometry* PaintGeometry = nullptr) const;

    TOptional<FVector> OrbitEye() const;
    void FocusCave();
    void ResetOrbit();
    void LeaveSurface(AActor& Walker);
    void Resize(double Aspect);

    bool OnSurface() const { return Mode != EMode::Orbit; }
    void Land(AActor& Walker);
    void AlignToGravity(FVector Up);
    void SyncFacing(FVector Facing) const;
    void Follow(const AActor& Walker, const FFollowInput& Input, double DeltaSeconds);
    void Rotate(FVector2D Delta, FVector Up, bool bAiming, bool bLocked, bool bWork);
    void Zoom(double Delta, const GH::Building::FBuildArea* Area, const FVector* Point);
    void FramePlanet();
    bool ResetFollow();
    const FVector& Forward() const { return Heading; }
    const FVector& ViewHeading() const { return Building() ? Build.Heading : Heading; }
    double AimWeight() const { return AimAlpha; }
    bool CanAim() const { return Mode == EMode::Follow && NearView() && TargetDistance <= NearCameraCm; }
    bool NearView() const { return CurrentDistance <= NearCameraCm; }

    void StartBuild(FVector Up);
    void PanBuild(FVector2D Delta, const FVector* Point);
    void ResetBuild(bool bKeepDetached = false);
    struct FDragResult { bool bLook, bMoved, bDetached; };
    FDragResult EndBuildDrag();
    bool InBuildArea(const GH::Building::FBuildArea& Area) const;
    bool Detached() const { return Mode == EMode::Detached; }
    bool Building() const { return Mode == EMode::Build || Detached(); }

private:
    friend class FGHTraversalTest;
    friend class FGHArrivalTest;
    friend class FGHBrushTargetTest;
    friend class FGHStockHouseFullTest;

    void OpenEffects();
    void ClearEffects();
    void UpdateEffects(const FFollowInput& Input, bool bClose);
    void SetOrbit(FRotator Direction, double HeightM);
    void RotateOrbit(FVector2D Delta);
    void UpdateOrbit(double ZoomDelta = 0.);
    void UpdatePlanetDistance();
    void ZoomFollow(double Delta);
    void ZoomBuild(const GH::Building::FBuildArea& Area, double Delta, const FVector* Point);
    FVector BuildPosition(const FFollowInput& Input, double DeltaSeconds, const FQuat& Look);
    double ZoomScale(double Delta) const;
    double OrbitAltitude() const;

    enum class EMode : uint8 { Orbit, Follow, Build, Detached };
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

    // 施工视角独立于角色朝向，拖动和推拉按帧合并后统一探测。
    struct FBuild
    {
        FVector Heading = FVector::ZeroVector;
        double Elevation = 0.;
        FVector PendingMove = FVector::ZeroVector;
        FVector ZoomTravel = FVector::ZeroVector;
    } Build;
};
