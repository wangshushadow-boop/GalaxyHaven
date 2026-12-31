#include "UI/Surface/SGHPlanetView.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"

using Setting = GH::Options::EId;

void SGHPlanetView::ApplyWalkInput()
{
    if (Walker->IsShipLanding()) return StopWalkInput();
    const auto* Movement = Walker->GetCharacterMovement();
    const FVector Up = -Movement->GetGravityDirection();
    const FVector Input = Walk.Axes(Movement->IsFlying());
    const FVector Facing = CombatForward();
    Walker->AddMovementInput((Facing * Input.X + Up.Cross(Facing) * Input.Y + Up * Input.Z).GetSafeNormal());
    // 同一帧松开前进并按空格时，跳离方向取本次移动输入。
    if (Walk.bClimbJumpQueued)
    {
        Walker->RequestClimbJump(Walker->GetTraversal() == EGHTraversal::Climb);
        Walk.bClimbJumpQueued = false;
    }
}

bool SGHPlanetView::HandleMovementKey(const FKeyEvent& Event)
{
    if (Walker->IsShipLanding()) return false;
    const auto Key = Event.GetKey();
    if (Key == EKeys::P && bNetworkPlayer)
    {
        if (!Event.IsRepeat() && (Walker->AntiGravity().Active() ||
            (!Modes.Building() && !Modes.BagOpen() && !BlueprintControlsInput() && !EntryDrag().Pressed())))
            Walker->AntiGravity().Toggle();
        return true;
    }
    if (Key == EKeys::LeftShift || Key == EKeys::RightShift)
    {
        Walker->SetSprinting(Walk.Shift(Key, Preferences->On(Setting::SprintToggle), Event.IsRepeat()));
        return true;
    }
    if ((Key == EKeys::C || Key == EKeys::SpaceBar) && Walker->GetCharacterMovement()->IsFlying())
    {
        Walk.HeldKeys.Add(Key);
        return true;
    }
    if (Key == EKeys::C)
    {
        if (!Event.IsRepeat() && !Construction.Draft().Stroke && Walker->GetTraversal() == EGHTraversal::None && !Walker->Mount().IsMounted())
        {
            if (Walker->GetCharacterMovement()->bWantsToCrouch) Walker->UnCrouch();
            else if (Walker->GetCharacterMovement()->IsMovingOnGround())
            {
                Walk.SlideInputFrame = GFrameCounter;
                Walker->Crouch();
            }
        }
        return true;
    }
    if (Key == EKeys::SpaceBar)
    {
        if (Event.IsRepeat()) return true;
        if (Walker->GetTraversal() == EGHTraversal::Climb) Walk.bClimbJumpQueued = true;
        else if (Walker->bIsCrouched && Walker->Actions().Allows(EGHMotion::Jump)) Walker->UnCrouch();
        else if (Walker->CanJump()) Walker->Jump();
        return true;
    }
    if (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right)
    {
        if (!Event.IsRepeat() && UsingBuildView() && !HoldingStroke()) BuildFocus.PinTarget();
        if (!Event.IsRepeat() && (Key==EKeys::W || Key==EKeys::S))
        {
            Walk.Forward(Key == EKeys::W, Preferences->On(Setting::AutoRun));
            Walker->SetSprinting(Walk.Sprinting());
        }
        Walk.HeldKeys.Add(Key);
        return true;
    }
    return false;
}

void SGHPlanetView::StopWalkInput()
{
    Walk = {};
    if (Walker.IsValid())
    {
        Walker->StopJumping();
        Walker->RequestClimbJump(false);
        Walker->RequestRoll(false);
        Walker->SetSprinting(false);
    }
}
