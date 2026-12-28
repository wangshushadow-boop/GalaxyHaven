#include "UI/Surface/SGHPlanetView.h"
#include "Combat/GHImpactRouter.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHGroundItem.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"

FReply SGHPlanetView::KeyDown(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (Key == EKeys::Home && !Modes.PanelOpen() && !EntryDrag().Pressed() &&
        (!BlueprintActive() || !Blueprints->Typing()))
        return Event.IsRepeat() ? FReply::Handled() : RestoreFollow();
    if (Key == EKeys::Escape) return HandleSurfaceBack(Event);
    if (IsBuildFlying())
    {
        // 移动键由镜头逐帧读取。阻止 Q/E、冲刺和切换工具穿透到角色或组合面板。
        Camera.Controls.MarkMoved();
        return FReply::Handled();
    }
    if (HandleRotationKey(Event)) return FReply::Handled();
    if (Camera.Detached() && (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Q || Key == EKeys::E || Key == EKeys::LeftShift || Key == EKeys::RightShift ||
        Key == EKeys::SpaceBar || Key == EKeys::C || Key == EKeys::LeftControl || Key == EKeys::RightControl ||
        Key == EKeys::L || Key == EKeys::H)) return FReply::Handled();
    if (UsingBuildView() && Key == EKeys::F)
    {
        if (!Event.IsRepeat() && RotationTarget())
        {
            if (IsBuildLocked()) UnlockPlacement();
            else BuildFocus.Lock();
        }
        return FReply::Handled();
    }
    if (Construction.Draft().Frozen && Modes.UsingTool() && Key == EKeys::Enter)
        return Event.IsRepeat() ? FReply::Handled() : ConfirmStock();
    if (auto Reply = RoutePanelKey(Event); Reply.IsEventHandled()) return Reply;
    if (Modes.UsingTool() && Key == EKeys::Z)
    {
        if (!Event.IsRepeat()) Construction.Alignment.HoldFree(true);
        return FReply::Handled();
    }
    if ((Key == EKeys::LeftAlt || Key == EKeys::RightAlt) && !Event.IsRepeat() &&
        Modes.Placing() && !Modes.BagOpen())
        return AlignBuild(GH::Building::EAlignmentCommand::Auto);
    // 移动键在背包和拖放期间仍交给角色，Ctrl 留给物品拆分。
    if (Walker.IsValid() && !Modes.CampOpen() && HandleMovementKey(Event)) return FReply::Handled();
    // 组合瞄准只透传移动和视角键，不能同时发动武器、疾步或翻滚。
    if (BlueprintControlsInput()) return FReply::Handled();
    if (Walker.IsValid() && bNetworkPlayer && Key == EKeys::L && !Event.IsRepeat())
    {
        if (!Melee.QueueDash()) Walker->Actions().Input(EGHMotion::Dash);
        return FReply::Handled();
    }
    if (EntryDrag().Pressed()) return FReply::Handled();
    if (bNetworkPlayer && !Modes.BagOpen() && !Event.IsRepeat())
    {
        if (Key == EKeys::F9 && !Modes.CampOpen() && !Modes.Building() && Walker.IsValid())
        {
            if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>()) NotifyMelee(FX->CycleComfort());
            return FReply::Handled();
        }
        if (Key == EKeys::H && Walker.IsValid())
        {
            if (auto* Journey = Player->FindComponentByClass<UGHJourney>())
                Journey->Send(Walker->Mount().IsMounted() ? EGHAction::Dismount : EGHAction::Mount);
            return FReply::Handled();
        }
    }
    // 营地面板打开时也允许躲避反击。
    if (Modes.CampOpen() && Key != EKeys::LeftControl && Key != EKeys::RightControl) return FReply::Handled();
    if (!Modes.BagOpen() && Key == EKeys::F && !Event.IsRepeat())
    {
        if (auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>())
            if (auto* Item = Bag->NearestItem())
            {
                const int32 Request = Walker->Ranged().BowRequest();
                CancelBowInput();
                Walker->ServerPickUp(Item,Request);
            }
        return FReply::Handled();
    }
    if (!Modes.BagOpen() && Key == EKeys::Q && !Event.IsRepeat() && CycleCombatTarget())
        return FReply::Handled();
    if (Modes.BagOpen())
    {
        const auto Pack = PackWidget.Pin();
        if (Event.IsRepeat() || !bNetworkPlayer || !Pack || Pack->BlocksHotbar()) return FReply::Handled();
        using GH::Pack::EEntry;
        if (Key == EKeys::X) return UseEntry(EEntry::Empty,true);
        if (Key == EKeys::T) return UseEntry(EEntry::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (Key != EKeys::K && Key != EKeys::U) return FReply::Handled();
    }
    if (bNetworkPlayer && !Event.IsRepeat() && (Key == EKeys::K || Key == EKeys::U))
        return UseEntry(Key == EKeys::K ? GH::Pack::EEntry::Sword : GH::Pack::EEntry::Bow);
    if (!Walker.IsValid()) return FReply::Unhandled();
    if (Key == EKeys::V)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        return ShowPlanet();
    }
    if (!Modes.Building() && Key == EKeys::X && !Event.IsRepeat())
        return UseEntry(GH::Pack::EEntry::Empty);
    if (Key == EKeys::R && !Modes.Building() && !Event.IsRepeat()) return ReloadWeapon();
    if (Modes.Building() && !Event.IsRepeat())
    {
        if (Key == EKeys::T) return UseEntry(GH::Pack::EEntry::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (Modes.Action() == EGHBuildAction::Winch)
        {
            if (Key == EKeys::R) return ControlWinch(EGHBuildAction::Reel);
            if (Key == EKeys::X) return ControlWinch(EGHBuildAction::Release);
        }
        if (Key == EKeys::R && Modes.Action() == EGHBuildAction::StrikeJoint) return NextJoint();
    }
    if (Key == EKeys::LeftControl || Key == EKeys::RightControl)
    {
        if (Modes.Building()) return FReply::Handled();
        if (!Event.IsRepeat() && !Construction.Draft().Stroke && (!Camera.Controls.IsPressed() || bBowHeld) && Walker->GetTraversal() == EGHTraversal::None &&
            Walker->GetCharacterMovement()->IsMovingOnGround() && !Walker->bIsCrouched)
        {
            if (Melee.HasRequest() && Walker->RollCooldown() > 0.f)
                NotifyMelee(INVTEXT("翻滚冷却中，仍可松手出招"));
            else
            {
                SetAim(false);
                Walker->Actions().Input(EGHMotion::Roll);
                if (Melee.HasRequest() && !Walker->HasPendingRoll() && !Walker->Actions().View().bHasBuffer)
                    NotifyMelee(INVTEXT("当前动作尚不能翻滚"));
            }
        }
        return FReply::Handled();
    }
    return FReply::Unhandled();
}

FReply SGHPlanetView::KeyUp(FKey Key)
{
    if (Key == EKeys::R && BuildRotation)
    {
        const bool bTap = FPlatformTime::Seconds() <= BuildRotation->TapUntil;
        BuildRotation.Reset();
        if (bTap) RotateBuild(90);
        else if (BlueprintActive()) Blueprints->RefreshRotation();
        return FReply::Handled();
    }
    if (Key == EKeys::Z)
    {
        Construction.Alignment.HoldFree(false);
        if (Blueprints) Blueprints->HoldFree(false);
        return FReply::Handled();
    }
    if (Key == EKeys::Escape) return FReply::Handled();
    if (Walker.IsValid() && Key == EKeys::SpaceBar)
    {
        HeldKeys.Remove(EKeys::SpaceBar);
        Walker->StopJumping();
        return FReply::Handled();
    }
    if (!HeldKeys.Remove(Key)) return FReply::Unhandled();
    if (Walker.IsValid() && !bRunLocked && !bSprintLocked && !HeldKeys.Contains(EKeys::LeftShift) && !HeldKeys.Contains(EKeys::RightShift))
        Walker->SetSprinting(false);
    return FReply::Handled();
}
