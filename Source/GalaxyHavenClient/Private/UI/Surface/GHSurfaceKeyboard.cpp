#include "UI/GHResultText.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHShipComponent.h"
#include "Engine/World.h"
#include "Inventory/GHGroundItem.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"

FReply SGHPlanetView::KeyDown(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if ((Key == EKeys::Home || Key == EKeys::V) && !Event.IsRepeat() && UsingBuildView() && !HoldingStroke())
        BuildFocus.PinTarget();
    if (Key == EKeys::Home && !Modes.PanelOpen() && !EntryDrag().Pressed())
        return Event.IsRepeat() ? FReply::Handled() : RestoreFollow();
    if (Key == EKeys::Escape) return HandleSurfaceBack(Event);
    if (HandleAlignmentKey(Event)) return FReply::Handled();
    if (Construction.Draft().Frozen && Modes.UsingTool() && Key == EKeys::Enter)
        return Event.IsRepeat() ? FReply::Handled() : ConfirmStock();
    if ((Key == EKeys::LeftAlt || Key == EKeys::RightAlt) && UsingBuildView() && !Event.IsRepeat())
    {
        // 复位结束当前手势，随后松键不再触发轻按。
        EndBuildAdjustment();
        if (Modes.Placing() && !Construction.Draft().Stroke && !Construction.Draft().Frozen)
        {
            Construction.Alignment.ResetRotation();
            ClearBuildPreview();
            return FReply::Handled();
        }
    }
    if (auto Reply = RoutePanelKey(Event); Reply.IsEventHandled()) return Reply;
    // 移动键在背包和拖放期间仍交给角色，Ctrl 留给物品拆分。
    if (Walker.IsValid() && !Modes.CampOpen() && HandleMovementKey(Event)) return FReply::Handled();
    // 组合瞄准只透传移动和视角键，不能同时发动武器、疾步或翻滚。
    if (BlueprintControlsInput()) return FReply::Handled();
    if (Walker.IsValid() && (Key == EKeys::L || Key == EKeys::Z) && !Event.IsRepeat())
    {
        const auto* Game = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Journey = Player.IsValid() ? Player->FindComponentByClass<UGHJourney>() : nullptr;
        if (!Game || !Journey) return FReply::Handled();
        const bool bCycle = Key == EKeys::Z;
        const auto* Skill = Journey->State().Skills.SelectDash(Game->Catalogs().Skills(), Preferences->SelectedDash, bCycle);
        if (!Skill) return FReply::Handled();
        if (bCycle) Preferences->SelectedDash = Skill->Id;
        else if (!Combat.Melee.QueueDash(Skill->Id)) Walker->Actions().Input(EGHMotion::Dash, Skill->Id);
        return FReply::Handled();
    }
    if (EntryDrag().Pressed()) return FReply::Handled();
    if (!Modes.BagOpen() && !Event.IsRepeat())
    {
        if (Key == EKeys::F9 && !Modes.CampOpen() && !Modes.Building() && Walker.IsValid())
        {
            const FText Levels[] = {INVTEXT("战斗镜震与闪光已恢复"), INVTEXT("战斗镜震与闪光已减弱"), INVTEXT("战斗镜震与闪光已关闭")};
            const int32 Next = (int32(Preferences->Get(GH::Options::EId::Comfort)) + 1) % 3;
            Preferences->Set(GH::Options::EId::Comfort, Next);
            Combat.Notify(Levels[Next]);
            return FReply::Handled();
        }
        if (Key == EKeys::O && !Modes.CampOpen() && !Modes.Building() && Walker.IsValid() && Player.IsValid())
        {
            if (auto* Ship = Player->FindComponentByClass<UGHShipComponent>()) Ship->Toggle();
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
        RefreshPickup(); // 按键重新查询，不能提交过期的提示目标。
        if (auto* Item = Pickup.Selected<AGHGroundItem>())
        {
            const int32 DrawRequest = Walker->Ranged().BowRequest();
            Combat.CancelBow();
            Walker->ServerPickUp(FGHActionEpoch(*Walker.Get()), Item, DrawRequest);
        }
        else if (Walker.IsValid()) Walker->ShowToolFeedback(false, GH::UI::ResultText(Pickup.Verb, Pickup.Status()), 2.);
        return FReply::Handled();
    }
    if (!Modes.BagOpen() && Key == EKeys::Q && !Event.IsRepeat() && Combat.CycleTarget())
        return FReply::Handled();
    if (Modes.BagOpen())
    {
        const auto Pack = PackWidget.Pin();
        if (Event.IsRepeat() || !Pack || Pack->BlocksHotbar()) return FReply::Handled();
        using GH::Pack::EEntry;
        if (Key == EKeys::X) return UseEntry(EEntry::Empty,true);
        if (Key == EKeys::T) return UseEntry(EEntry::Winch);
        if (Key == EKeys::Y) return SelectAction(EGHBuildAction::StrikeJoint);
        if (Key != EKeys::K && Key != EKeys::U) return FReply::Handled();
    }
    if (!Event.IsRepeat() && (Key == EKeys::K || Key == EKeys::U))
        return UseEntry(Key == EKeys::K ? GH::Pack::EEntry::Sword : GH::Pack::EEntry::Bow);
    if (!Walker.IsValid()) return FReply::Unhandled();
    if (Key == EKeys::V)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        return ShowPlanet();
    }
    if (!Modes.Building() && Key == EKeys::X && !Event.IsRepeat())
        return UseEntry(GH::Pack::EEntry::Empty);
    if (Key == EKeys::R && !Modes.Building() && !Event.IsRepeat()) return Combat.ReloadWeapon();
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
        if (!Event.IsRepeat() && !Modes.Building() && !Modes.BagOpen())
        {
            // 组合修饰键可能在松开时才派发一次轻按，此时没有持续按压。
            Walk.bRollHeld = InputBindings.IsDown(Key);
            TryRoll(true);
        }
        return FReply::Handled();
    }
    return FReply::Unhandled();
}

void SGHPlanetView::TryRoll(bool bPressed)
{
    if (Modes.Building() || Modes.BagOpen() || BlueprintControlsInput() || Walker->Mount().IsMounted() ||
        Walker->Health() <= 0)
    {
        Walk.bRollHeld = false;
        return;
    }
    if (Walker->HasPendingRoll() || Walker->GetTraversal() != EGHTraversal::None ||
        !Walker->GetCharacterMovement()->IsMovingOnGround() || Walker->bIsCrouched ||
        Construction.Draft().Stroke || (PointerInput.IsPressed() && !Combat.Bow.Held())) return;
    const bool bCooling = Walker->RollCooldown() > 0.f;
    if (bCooling && Combat.Melee.HasRequest())
    {
        if (bPressed) Combat.Notify(INVTEXT("翻滚冷却中，仍可松手出招"));
        return;
    }
    // 续滚只在能起步时提交，不反复刷新轻按缓存，松手后不会额外多滚一次。
    if (!bPressed && (bCooling || !Walker->Actions().Allows(EGHMotion::Roll))) return;
    Combat.SetAim(false);
    Walker->Actions().Input(EGHMotion::Roll);
    if (bPressed && Combat.Melee.HasRequest() && !Walker->HasPendingRoll() && !Walker->Actions().View().bHasBuffer)
        Combat.Notify(INVTEXT("当前动作尚不能翻滚"));
}

FReply SGHPlanetView::KeyUp(FKey Key)
{
    if (Key == EKeys::LeftControl || Key == EKeys::RightControl)
    {
        Walk.bRollHeld = false;
        return FReply::Handled();
    }
    if (IsBuildAdjusting(Key))
    {
        const bool bCycle = Key == EKeys::R && FPlatformTime::Seconds() <= BuildAdjustment->TapUntil;
        EndBuildAdjustment();
        if (auto* Target = AlignmentTarget(); bCycle && Target)
        {
            Target->CyclePose(Preferences->On(GH::Options::EId::Reverse));
            RefreshAlignment();
        }
        return FReply::Handled();
    }
    if (Key == EKeys::Escape) return FReply::Handled();
    if (Walker.IsValid() && Key == EKeys::SpaceBar)
    {
        // 松键只结束飞行上升。单次起跳由 UE 在移动步消费后清除，避免短按被提前取消。
        Walk.HeldKeys.Remove(EKeys::SpaceBar);
        return FReply::Handled();
    }
    if (!Walk.HeldKeys.Remove(Key)) return FReply::Unhandled();
    if (Walker.IsValid() && !Walk.Sprinting())
        Walker->SetSprinting(false);
    return FReply::Handled();
}
