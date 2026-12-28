#include "UI/Surface/SGHPlanetView.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"

using Setting = GH::Options::EId;

void SGHPlanetView::ApplyWalkInput()
{
    const auto Held = [this](FKey Key, FKey Arrow) { return HeldKeys.Contains(Key) || HeldKeys.Contains(Arrow); };
    const double Forward = (bRunLocked || Held(EKeys::W,EKeys::Up)) - Held(EKeys::S,EKeys::Down);
    const double Right = Held(EKeys::D,EKeys::Right) - Held(EKeys::A,EKeys::Left);
    const auto* Movement = Walker->GetCharacterMovement();
    const FVector Up = -Movement->GetGravityDirection();
    const double Vertical = Movement->IsFlying() ?
        HeldKeys.Contains(EKeys::SpaceBar) - HeldKeys.Contains(EKeys::C) : 0.;
    const FVector Facing = CombatForward();
    Walker->AddMovementInput((Facing * Forward + Up.Cross(Facing) * Right + Up * Vertical).GetSafeNormal());
}

bool SGHPlanetView::HandleMovementKey(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (Key == EKeys::LeftShift || Key == EKeys::RightShift)
    {
        if (IsBuildLocked()) return true;
        HeldKeys.Add(Key);
        if (!Event.IsRepeat() && Preferences->On(Setting::SprintToggle)) bSprintLocked=!bSprintLocked;
        Walker->SetSprinting(bSprintLocked || !Preferences->On(Setting::SprintToggle) || bRunLocked);
        return true;
    }
    if ((Key == EKeys::C || Key == EKeys::SpaceBar) && Walker->GetCharacterMovement()->IsFlying())
    {
        HeldKeys.Add(Key);
        return true;
    }
    if (Key == EKeys::C)
    {
        if (!Event.IsRepeat() && !Construction.Draft().Stroke && Walker->GetTraversal() == EGHTraversal::None && !Walker->Mount().IsMounted())
        {
            if (Walker->GetCharacterMovement()->bWantsToCrouch) Walker->UnCrouch();
            else if (Walker->GetCharacterMovement()->IsMovingOnGround())
            {
                SlideInputFrame = GFrameCounter;
                Walker->Crouch();
            }
        }
        return true;
    }
    if (Key == EKeys::SpaceBar)
    {
        if (!Walker->Actions().Allows(EGHMotion::Jump)) return true;
        if (Walker->bIsCrouched)
        {
            Walker->UnCrouch();
            return true;
        }
        if (!Event.IsRepeat() && Walker->GetCharacterMovement()->IsMovingOnGround()) Walker->Jump();
        return true;
    }
    if (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right)
    {
        if (!Camera.Controls.IsBuildDrag() && Camera.Building())
        {
            Camera.ResetBuild();
            if (!IsBuildLocked()) UnlockPlacement();
        }
        if (!Event.IsRepeat() && (Key==EKeys::W || Key==EKeys::S))
        {
            const auto Now=FPlatformTime::Seconds();
            bRunLocked=Key==EKeys::W && Preferences->On(Setting::AutoRun) && !bRunLocked && Now-LastForward<.32;
            LastForward=Key==EKeys::W && !bRunLocked ? Now : -1.;
            Walker->SetSprinting(bRunLocked || bSprintLocked ||
                (!Preferences->On(Setting::SprintToggle) &&
                 (HeldKeys.Contains(EKeys::LeftShift) || HeldKeys.Contains(EKeys::RightShift))));
        }
        HeldKeys.Add(Key);
        return true;
    }
    return false;
}

void SGHPlanetView::StopWalkInput()
{
    HeldKeys.Reset();
    bRunLocked=bSprintLocked=false;
    LastForward=-1.;
    if (Walker.IsValid())
    {
        Walker->StopJumping();
        Walker->RequestRoll(false);
        Walker->SetSprinting(false);
    }
}
