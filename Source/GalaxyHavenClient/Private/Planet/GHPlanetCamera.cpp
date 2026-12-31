#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Settings/SGHSettingsMenu.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHGunPresentation.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMesh.h"

void SGHPlanetView::UpdateSceneCamera(const FGeometry& Geometry)
{
    // 外部视角拥有控制权时，即使 Pawn 发生变化，也等交还视角后再重新绑定。
    const auto Change = Camera.SyncOwnership(IsMouseLook());
    if (Camera.Suspended())
    {
        if (Change == FGHCamera::EOwnership::Suspended)
        {
            InterruptInput(GH::Planet::EInputLoss::SwitchMode);
            // 外部镜头仍会渲染世界组件。撤下轮廓和旧报价，保留蓝图编辑会话。
            if (Blueprints) Blueprints->Suspend();
            if (Walker.IsValid()) Walker->Hands().PreviewCarry(false);
            SyncBuildSession();
            ReleaseViewCapture();
        }
        return;
    }
    // 同一帧内重新接管原角色也必须丢弃旧输入和施工回执等待。
    const bool bChanged = bNetworkPlayer && (Walker.IsStale() ||
        (Walker.IsValid() && (!Player.IsValid() || Player->GetPawn() != Walker.Get() || !WalkerEpoch.Matches(*Walker.Get()))));
    if (bChanged || (Camera.OnSurface() && !Camera.Actor()))
    {
        if (bChanged) Placements = {};
        const bool bReturn = Camera.OnSurface();
        ReleaseCamera();
        Camera.RequestLanding(bReturn);
        ReleaseViewCapture();
    }
    const auto Size = Geometry.GetLocalSize();
    const double Aspect = Size.X / FMath::Max(1.0, double(Size.Y));
    if (Camera.Actor())
    {
        if (Change == FGHCamera::EOwnership::ResumeLook || Change == FGHCamera::EOwnership::Resumed)
            SyncBuildSession();
        Camera.Resize(Aspect);
        if (Change == FGHCamera::EOwnership::ResumeLook && HasAnyUserFocus().IsSet())
            ApplyViewReply(SetViewCapture(true));
        else if (Change == FGHCamera::EOwnership::Resumed && Menu->Active() && HasKeyboardFocus())
            ApplyViewReply(FReply::Handled().SetUserFocus(Menu.ToSharedRef()));
        return;
    }
    if (!Scene.IsValid() || !Scene->IsReady() || !Player.IsValid()) return;
    if (bNetworkPlayer)
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(Player->GetPawn());
        if (!Pawn || !Pawn->CanSendInput()) return;
    }
    auto* Material = TerrainMaterial.Get();
    if (!Material) return;

    auto* Actor = Camera.Open(*Player.Get(), *Preferences, Terrain, Aspect);
    if (!Actor) return;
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
    if (Camera.PendingLanding())
    {
        // 资源错误时停在全景，允许手动重试，不在每帧重建场景。
        Camera.RequestLanding(false);
        const FReply Reply = ToggleLanding();
        // 等待场景或新角色期间，玩家可能已转到设置或调试窗口。
        if (Camera.OnSurface() && HasAnyUserFocus().IsSet()) ApplyViewReply(Reply);
    }
}

void SGHPlanetView::ReleaseCamera()
{
    if (Blueprints) Blueprints->Close();
    DismissPanel();
    ChangeTool({});
    InterruptInput(GH::Planet::EInputLoss::SwitchMode);
    RangedFlash = RangedFlashDuration = 0.f;
    if (Walker.IsValid()) Walker->Hands().PreviewCarry(false);
    Pickup = GH::Interaction::FOption(GH::Interaction::EVerb::PickUp);
    Walker.Reset();
    Camera.Close();
}

FReply SGHPlanetView::RestoreFollow()
{
    Camera.ResetFollow();
    if (!Camera.OnSurface()) return ToggleLanding();
    return FReply::Handled();
}

FReply SGHPlanetView::ShowPlanet()
{
    SetAim(false);
    Camera.FramePlanet();
    return FReply::Handled();
}

FReply SGHPlanetView::ToggleLanding()
{
    if (!Player.IsValid() || !Scene.IsValid() || !Scene->IsReady() || !Camera.Active()) return FReply::Handled();
    if (!Walker.IsValid())
    {
        Walker = bNetworkPlayer ? Cast<AGHPlanetCharacter>(Player->GetPawn()) : Scene->Land(*Player.Get());
        bLandingFailed = !Walker.IsValid();
        if (bLandingFailed) return FReply::Handled();
        WalkerEpoch = FGHActionEpoch(*Walker.Get());
        bCharacterFailed = !Suit.Attach(*Walker.Get());
        if (bCharacterFailed)
        {
            Walker.Reset();
            return FReply::Handled();
        }
    }
    InterruptInput(GH::Planet::EInputLoss::SwitchMode);
    if (Camera.OnSurface())
    {
        if (BlueprintActive()) Blueprints->Close();
        DismissPanel();
        Camera.SetMode(FGHCamera::EMode::Orbit, *Walker.Get());
    }
    else
    {
        Camera.SetMode(FGHCamera::EMode::Follow, *Walker.Get());
        UpdateFollowCamera();
    }
    SyncBuildSession();
    return SetViewCapture(Camera.OnSurface() && !Preferences->On(GH::Options::EId::Cursor));
}

void SGHPlanetView::RotateView(FVector2D Delta)
{
    if (Camera.OnSurface() && !Walker.IsValid()) return;
    const FVector Up = Walker.IsValid() ? -Walker->GetCharacterMovement()->GetGravityDirection() : FVector::UpVector;
    Camera.Rotate(Delta, Up, bAiming, LockedTarget.IsValid(), IsMouseLook() && HasTerrainTool());
}

FReply SGHPlanetView::ZoomCamera(double Delta)
{
    Camera.Zoom(Delta);
    return FReply::Handled();
}

void SGHPlanetView::UpdateFollowCamera(double DeltaSeconds)
{
    if (!Camera.OnSurface() || !Walker.IsValid() || !Camera.Active()) return;
    Camera.AlignToGravity(-Walker->GetCharacterMovement()->GetGravityDirection());
    FGHCamera::FFollowInput Input;
    Input.Facing = CombatForward();
    if (const auto* Target = LockedTarget.Get())
    {
        Input.LockPoint = Target->GetActorLocation();
        Input.bOffsetLock = GH::Planet::IsRanged(Walker->HeldItem());
    }
    Input.bAiming = bAiming;
    Input.bRangedView = UsesLookCamera() && HasAimWeapon();
    Input.bWorkLift = UsesLookCamera() && HasTerrainTool();
    Input.bCombatView = IsMouseLook() && HasKeyboardFocus();
    Input.bBowHeld = Bow.Held();
    if (Input.bCombatView) Input.RecoilDegrees = GH::Planet::GunRecoil(*Walker).CameraDeg;
    Camera.Follow(*Walker.Get(), Input, DeltaSeconds);
}
