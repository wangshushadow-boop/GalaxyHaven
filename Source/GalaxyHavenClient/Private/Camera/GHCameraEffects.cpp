#include "Camera/GHCamera.h"
#include "Camera/CameraActor.h"
#include "Combat/GHImpactRouter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "Settings/GHPlayerSettings.h"

namespace
{
    // 只给主视图追加隐藏项。手持物和载具可能在贴身期间重新挂接。
    void HideBranch(FSceneView& View, const USceneComponent& Root)
    {
        if (const auto* Part = Cast<UPrimitiveComponent>(&Root); Part && Part->IsRegistered())
            View.HiddenPrimitives.Add(Part->GetPrimitiveSceneId());
        for (const USceneComponent* Child : Root.GetAttachChildren())
            if (Child) HideBranch(View, *Child);
    }
}

class FGHCameraEffects final : public FWorldSceneViewExtension
{
public:
    FGHCameraEffects(const FAutoRegister& AutoReg, APlayerController* Player, ACameraActor* Actor)
        : FWorldSceneViewExtension(AutoReg, Player->GetWorld()), Owner(Player), Lens(Actor) {}

    TWeakObjectPtr<APlayerController> Owner;
    TWeakObjectPtr<ACameraActor> Lens;
    TWeakObjectPtr<ACharacter> Subject;
    bool bClose = false, bImpact = false;
    double Scale = 0., Recoil = 0., Start = 0.;
    FGHImpactShake Impact;

    void Play(const AActor& Source, FGHImpactShake& Shake)
    {
        if (!bImpact || Subject.Get() != &Source || !Owner.IsValid() || !Lens.IsValid() ||
            Owner->GetViewTarget() != Lens.Get() || Shake.Duration <= 0. || Shake.Degrees <= 0.) return;
        Start = Source.GetWorld()->GetTimeSeconds();
        Impact = Shake;
        Shake.bPlayed = true;
    }

    void SetupView(FSceneViewFamily&, FSceneView& View) override
    {
        if (!bClose && Impact.Duration <= 0. && Recoil == 0.) return;
        if (!Subject.IsValid() || !Lens.IsValid() || !View.bIsGameView || View.bIsSceneCapture ||
            View.bIsReflectionCapture || View.bIsPlanarReflection || View.ViewActor.ActorUniqueId != Lens->GetUniqueID()) return;
        const auto* Local = Owner.IsValid() ? Owner->GetLocalPlayer() : nullptr;
        if (!Local || View.PlayerIndex != Local->GetControllerId()) return;
        if (bClose && Subject->GetMesh()) HideBranch(View, *Subject->GetMesh());

        // 后坐力与命中镜震只作用于渲染，不改变控制朝向和瞄准射线。
        if (Impact.Duration <= 0. && Recoil == 0.) return;
        if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsActive()) return;
        double Kick = 0.;
        if (Impact.Duration > 0. && GetWorld())
        {
            const double T = (GetWorld()->GetTimeSeconds() - Start) / Impact.Duration;
            if (T >= 0. && T < 1.)
                Kick = Impact.Degrees * FMath::Square(1.-T) * FMath::Cos(UE_TWO_PI*T);
            else Impact.Duration = 0.;
        }
        if (Kick == 0. && Recoil == 0.) return;
        const FRotator Offset(Scale*(Recoil + Kick), Scale*Impact.Side*.55*Kick, 0.);
        View.ViewRotation = (View.ViewRotation.Quaternion()*Offset.Quaternion()).Rotator();
        View.UpdateViewMatrix();
    }
};

void FGHCamera::OpenEffects()
{
    Effects = FSceneViewExtensions::NewExtension<FGHCameraEffects>(Owner.Get(), Camera.Get());
    if (auto* FX = Owner->GetWorld()->GetSubsystem<UGHImpactRouter>())
        FX->OnImpactShake.AddSP(Effects.ToSharedRef(), &FGHCameraEffects::Play);
}

void FGHCamera::ClearEffects()
{
    if (!Effects) return;
    Effects->Subject.Reset();
    Effects->bClose = false;
    StopFeedback();
}

void FGHCamera::StopFeedback()
{
    if (!Effects) return;
    Effects->bImpact = false;
    Effects->Impact = {};
    Effects->Recoil = 0.;
}

void FGHCamera::UpdateEffects(const FFollowInput& Input, bool bClose)
{
    Effects->Subject = Cast<ACharacter>(Subject.Get());
    Effects->bClose = bClose;
    if (!Input.bCombatView || Mode != EMode::Follow || bFramePlanet || !NearView()) return StopFeedback();
    const auto* FX = Camera->GetWorld()->GetSubsystem<UGHImpactRouter>();
    Effects->Scale = Preferences->Get(GH::Options::EId::Shake) * (FX ? FX->ComfortScale() : 1.);
    if (Effects->Scale <= 0.) return StopFeedback();
    Effects->bImpact = !Input.bAiming && !Input.bBowHeld;
    if (!Effects->bImpact) Effects->Impact = {};
    Effects->Recoil = Input.RecoilDegrees * (1. - .35*AimAlpha);
}
