#include "Camera/GHCamera.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Settings/GHPlayerSettings.h"

AActor* FGHCamera::Actor() const
{
    return Camera.Get();
}

bool FGHCamera::Active() const
{
    return Camera.IsValid() && Owner.IsValid() && Owner->GetViewTarget() == Camera.Get();
}

FGHCamera::EOwnership FGHCamera::SyncOwnership(bool bLook)
{
    const bool bNowSuspended = Suspended();
    if (bSuspended == bNowSuspended) return EOwnership::Unchanged;
    bSuspended = bNowSuspended;
    if (!bSuspended) return bResumeLook ? EOwnership::ResumeLook : EOwnership::Resumed;
    bResumeLook = bLook;
    ClearEffects();
    return EOwnership::Suspended;
}

AActor* FGHCamera::Open(APlayerController& Player, const UGHPlayerSettings& Settings,
    TSharedPtr<const GH::Planet::FHomeTerrain> Surface, double Aspect)
{
    if (Owner.IsValid()) Close();
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    auto* Actor = Player.GetWorld()->SpawnActor<ACameraActor>(Spawn);
    if (!Actor) return nullptr;
    Camera = Actor;
    Terrain = MoveTemp(Surface);
    Preferences = &Settings;
    AspectRatio = Aspect;
    auto* Lens = Actor->GetCameraComponent();
    Lens->SetConstraintAspectRatio(false);
    Lens->bOverrideAspectRatioAxisConstraint = true;
    Lens->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    auto& Post = Lens->PostProcessSettings;
    Post.bOverride_AutoExposureMethod = true;
    Post.AutoExposureMethod = AEM_Manual;
    Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Post.AutoExposureApplyPhysicalCameraExposure = false;
    Post.bOverride_AutoExposureBias = true;
    Post.AutoExposureBias = 0;
    Post.bOverride_MotionBlurAmount = true;
    Post.MotionBlurAmount = 0;
    ResetOrbit();
    // 本地镜头接管期间，延迟到达的角色重启和服务器视角同步都不应覆盖它。
    Owner = &Player;
    PreviousView = Player.GetViewTarget();
    bAutoManage = Player.bAutoManageActiveCameraTarget;
    Player.bAutoManageActiveCameraTarget = false;
    Manager = Player.PlayerCameraManager;
    if (auto* View = Manager.Get())
    {
        bClientView = View->bClientSimulatingViewTarget;
        View->bClientSimulatingViewTarget = true;
    }
    Player.SetViewTarget(Actor);
    OpenEffects();
    return Actor;
}

void FGHCamera::Close()
{
    ClearEffects();
    Effects.Reset();
    if (auto* View = Manager.Get()) View->bClientSimulatingViewTarget = bClientView;
    if (auto* Player = Owner.Get())
    {
        Player->bAutoManageActiveCameraTarget = bAutoManage;
        if (Camera.IsValid() && Player->GetViewTarget() == Camera.Get())
        {
            AActor* Previous = PreviousView.Get();
            if (!Previous || Previous == Subject.Get()) Previous = Player->GetPawn();
            Player->SetViewTarget(Previous ? Previous : Player);
        }
    }
    if (auto* Actor = Camera.Get()) Actor->Destroy();
    *this = {};
}

void FGHCamera::SyncFacing(FVector Facing) const
{
    // 朝向随 UE 移动包发送，镜头的肩偏、后坐力和自由飞行不写回角色方向。
    if (Active() && OnSurface()) Owner->SetControlRotation(Facing.Rotation());
}

void FGHCamera::Zoom(double Delta, const GH::Building::FBuildArea* Area, const FVector* Point)
{
    if (!Active()) return;
    if (!OnSurface()) UpdateOrbit(Delta);
    else if (!Building()) ZoomFollow(Delta);
    else if (Area)
    {
        Controls.MarkMoved();
        ZoomBuild(*Area, Delta, Point);
    }
}

double FGHCamera::ZoomScale(double Delta) const
{
    return FMath::Pow(Preferences->Get(GH::Options::EId::Zoom), Delta);
}
