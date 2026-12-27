#include "Planet/SGHPlanetView.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHMeleeContact.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"

bool SGHPlanetView::CanAttackWithPointer() const
{
    if (!bWalking || !bNetworkPlayer || Modes.Building() || !Walker.IsValid() || !Player.IsValid()) return false;
    const auto Item = Walker->HeldItem();
    return GH::Planet::IsRanged(Item) || (IsMouseLook() && GH::Planet::CanMelee(Item));
}

FReply SGHPlanetView::BeginAttack(const FPointerEvent& Mouse)
{
    if (!IsMouseLook())
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        if (!IsWorldPoint(LastPoint)) return FReply::Handled();
    }
    if (Melee.PendingRelease()) UpdateMelee();
    if (Melee.HasRequest() || Walker->Health() <= 0 || Walker->GetTraversal() != EGHTraversal::None)
        return FReply::Handled();
    if (Walker->HeldItem() == EGHHeldItem::Firearm)
    {
        Walker->Ranged().UseFirearm(BowAim());
        return FReply::Handled();
    }
    if (Walker->HeldItem() == EGHHeldItem::Bow)
    {
        if (bBowHeld || QueuedBow) return FReply::Handled();
        auto& Ranged = Walker->Ranged();
        if (Ranged.BowCooldown() > 0.)
            QueuedBow = FQueuedBow{Walker->Actions().Life(),Walker->Mount().SeatRevision(),IsMouseLook(),{}};
        else if (Ranged.BeginBow(BowAim()))
            BowSound(EBowSound::Draw);
        else return FReply::Handled();
        bBowHeld = true;
        // 自由光标拉弓只捕获松键和拖动，保持镜头不动。
        return IsMouseLook() ? FReply::Handled() : CapturePress();
    }
    if (Melee.IsHeld() || GuardLife || !Walker->IsLocallyControlled() || Walker->Mount().IsMounted())
        return FReply::Handled();
    // 右键已松开就能立刻按剑击，不能等松防回包才开始计时。练习格挡仍需走完。
    const auto Frame = Walker->Actions().View().Frame;
    if (Frame.Motion == EGHMotion::Guard && (!Frame.bSword || Frame.WeaponEntry != Walker->Hands().HeldEntry()))
        return FReply::Handled();
    MeleeNoticeUntil = 0.;
    auto* Journal = Player->FindComponentByClass<UGHJourney>();
    // 剑击由专服在挥剑时找目标，只有空手在按下时绑定一只兽。
    AGHBeast* Target = nullptr;
    if (Journal && Walker->HeldItem() != EGHHeldItem::Sword)
    {
        const auto* Camp = Journal->State().Camp.Get();
        // 锁定距离大于可攻击距离，够不到时照常空挥。
        Target = LockedTarget.Get();
        if (!LockedEncounter)
            Target = GH::Melee::SelectTarget(*Walker.Get(), IsValid(Camp) ? Camp->Beast.Get() : nullptr);
        else if (Target && (Target->Encounter() != LockedEncounter || !Target->Health() || !Target->CanReach(*Walker.Get())))
            Target = nullptr;
    }
    Melee.Press([Journal, Target] { return Journal ? Journal->Send(EGHAction::Charge, 0, Target) : 0; });
    return FReply::Handled();
}

FReply SGHPlanetView::EndAttack(const FPointerEvent& Mouse)
{
    if (bBowHeld)
    {
        const bool bLook = IsMouseLook();
        if (!bLook) LastPoint = Mouse.GetScreenSpacePosition();
        bBowHeld = false;
        if (HasAimWeapon() && HasMouseCapture() && (bLook || IsWorldPoint(LastPoint)))
        {
            if (QueuedBow) QueuedBow->ReleasedAim = BowAim();
            else ReleaseArrow(BowAim());
        }
        else CancelBowInput();
        return FinishToolPress(bLook, Construction.Draft().Frozen.IsSet());
    }

    Melee.Release();
    // 等同批 Ctrl、滑铲和疾步输入到齐，在发包前处理松键。只等 Slate 的绘制更新会在低帧时多蓄一帧。
    if (Melee.PendingRelease() && !ReleaseTick.IsValid())
    {
        ReleaseTick = FWorldDelegates::OnWorldTickStart.AddSPLambda(this,
            [this](UWorld* World, ELevelTick, float)
            {
                if (Walker.IsValid() && Walker->GetWorld() != World) return;
                FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
                ReleaseTick.Reset();
                if (Melee.PendingRelease()) UpdateMelee();
            });
    }
    return FReply::Handled();
}

FReply SGHPlanetView::ReloadWeapon()
{
    if (GH::Planet::IsRanged(Walker->HeldItem()))
        Walker->Ranged().Reload();
    else if (IsShooting())
    {
        BlockGun.SwitchMode();
        ClearBuildPreview();
        PointerState.CancelClick();
    }
    else return FReply::Unhandled();
    return FReply::Handled();
}

void SGHPlanetView::UpdateCombatInput()
{
    UpdateCombatFocus();
    if (bAiming && (!IsMouseLook() || !HasAimWeapon())) SetAim(false);
    if (Melee.HasRequest()) UpdateMelee();
    BowTarget.Reset();
    bOutsideBowSeat = false;
    if (bBowHeld && (!HasAimWeapon() || (!QueuedBow && !Walker->Ranged().DrawingBow()) || !HasMouseCapture()))
        CancelBowInput();
    if (QueuedBow) UpdateQueuedBow();
}

void SGHPlanetView::UpdateAimFeedback(float DeltaSeconds)
{
    // 相机更新后只采样一次，瞄准同步、准星和目标标签共享结果。按下和松开仍即时采样。
    const auto HeldItem = Walker->HeldItem();
    if (GH::Planet::IsRanged(HeldItem) && ((IsMouseLook() && !Modes.Building()) || HasFreeAimPoint()))
    {
        AGHBeast* Target = nullptr;
        FVector Point = FVector::ZeroVector;
        const FVector Direction = BowAim(&Target, &Point);
        const auto& Seat = Walker->Mount();
        bOutsideBowSeat = Seat.IsMounted() && !Seat.AllowsBow(Direction);
        if (!bOutsideBowSeat) BowTarget = Target;
        if (HeldItem == EGHHeldItem::Firearm)
            Walker->Ranged().AimFirearm(bAiming ? Direction : FVector::ZeroVector);
        else Walker->Ranged().PreviewBow(Direction, float(AimAlpha), Point);
        if (bBowHeld) Walker->Ranged().AimBow(Direction);
    }
    RangedFlash = FMath::Max(0.f, RangedFlash - DeltaSeconds);
    if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>())
    {
        FX->AllowCamera(IsMouseLook() && !bAiming && !Modes.Building() && !bBowHeld && HasKeyboardFocus());
        // 箭可能在换枪后才命中，以服务端回执区分来源，锁定本次提示的时长。
        const bool bArrowHit = FX->TakeArrow();
        const bool bFirearmHit = FX->TakeFirearm();
        if (bArrowHit) BowSound(EBowSound::Hit);
        if (bArrowHit || bFirearmHit)
        {
            const auto Id = bFirearmHit ? EGHParam::FirearmHitMs : EGHParam::BowHitMs;
            RangedFlash = RangedFlashDuration = float(GH::Debug::Read(Walker->GetWorld(),Id) * .001);
        }
        if (FX->TakeTooFar()) NotifyMelee(INVTEXT("靠近后出招"));
    }
}

bool SGHPlanetView::HasAimWeapon() const
{
    if (!Walker.IsValid() || Modes.Building() || Modes.CampOpen() || BlueprintControlsInput()) return false;
    // 只有明确支持过肩瞄准的武器才启用变焦、瞄准灵敏度和射击准星。
    const auto Item = Walker->HeldItem();
    return GH::Planet::IsRanged(Item) || Item == EGHHeldItem::BlockGun;
}

void SGHPlanetView::SetAim(bool bEnable)
{
    bAiming = bEnable && HasAimWeapon();
    if (Walker.IsValid())
    {
        // 防御和锁定仍可面向目标侧移，镜头不进入瞄准状态。
        Walker->SetAiming(bAiming || bGuardConfirmed || LockedTarget.IsValid());
        if (!bAiming)
        {
            Walker->Ranged().PreviewBow(FVector::ZeroVector, 0.f);
            Walker->Ranged().AimFirearm(FVector::ZeroVector);
        }
    }
}

void SGHPlanetView::CancelAttacks(GH::Planet::EInputLoss Reason)
{
    const GH::Planet::FAttackInput Input{Melee.IsHeld(), bBowHeld, QueuedBow && !QueuedBow->bLook && QueuedBow->ReleasedAim};
    if (Input.CancelBow(Reason)) CancelBowInput();
    if (Input.CancelMelee(Reason)) CancelMelee();
}

FVector SGHPlanetView::BowAim(AGHBeast** OutHit, FVector* OutPoint) const
{
    FVector Eye, Aim;
    if (!Walker.IsValid() || !Player.IsValid() || !AimRay(AimPoint(), Eye, Aim)) return FVector::ZeroVector;
    return Walker->Ranged().SightDirection(Eye, Aim, OutHit, OutPoint);
}

void SGHPlanetView::CancelBowInput()
{
    QueuedBow.Reset();
    bBowHeld = false;
    if (Walker.IsValid()) Walker->Ranged().CancelBow();
}

void SGHPlanetView::ReleaseArrow(FVector Direction)
{
    auto& Ranged = Walker->Ranged();
    if (!Ranged.DrawingBow()) return;
    if (Ranged.BowDrawWait() > 0.)
    {
        // 已松手的点射仍要完成本次起拉，不能套用到换装后新开的弓上。
        Ranged.AimBow(Direction);
        if (!Ranged.DrawingBow()) return;
        QueuedBow = FQueuedBow{Walker->Actions().Life(),Walker->Mount().SeatRevision(),UsesLookCamera(),
            Direction,Ranged.BowRequest()};
        return;
    }
    Ranged.ReleaseBow(Direction);
    if (Ranged.BowCooldown() > 0.) BowSound(EBowSound::Release);
}

void SGHPlanetView::UpdateQueuedBow()
{
    // 只保留下一箭。切换装备、上下车、翻滚或失焦后不能补射。
    if (!HasAimWeapon() || Walker->HeldItem() != EGHHeldItem::Bow || Walker->Health() <= 0 ||
        Walker->GetTraversal() != EGHTraversal::None || Walker->Actions().Life() != QueuedBow->Life ||
        Walker->Mount().SeatRevision() != QueuedBow->Seat || UsesLookCamera() != QueuedBow->bLook)
        return CancelBowInput();
    auto& Ranged = Walker->Ranged();
    if (QueuedBow->Request)
    {
        if (QueuedBow->Request != Ranged.BowRequest())
        {
            QueuedBow.Reset();
            return;
        }
        if (Ranged.BowDrawWait() > 0.) return;
        const FVector Direction = *QueuedBow->ReleasedAim;
        QueuedBow.Reset();
        ReleaseArrow(Direction);
        return;
    }
    if (Ranged.BowCooldown() > 0.) return;
    const auto ReleasedAim = QueuedBow->ReleasedAim;
    QueuedBow.Reset();
    // 点射沿用松手时的方向，仍按住则从冷却结束时起算拉弓时间。
    const FVector Direction = ReleasedAim ? *ReleasedAim : BowAim();
    if (!Ranged.BeginBow(Direction)) return CancelBowInput();
    BowSound(EBowSound::Draw);
    if (ReleasedAim) ReleaseArrow(Direction);
}

void SGHPlanetView::CancelMelee()
{
    if (Walker.IsValid()) Walker->Actions().CancelLocalMelee();
    Melee.Reset();
    MeleeNoticeUntil = 0.;
}

void SGHPlanetView::NotifyMelee(const FText& Notice)
{
    MeleeNotice = Notice;
    MeleeNoticeUntil = FPlatformTime::Seconds() + .001 * GH::Debug::Read(Walker->GetWorld(), EGHParam::MeleeNoticeMs);
}

void SGHPlanetView::UpdateMelee()
{
    if (!Walker.IsValid() || !Player.IsValid() || !UsesLookCamera() || Modes.Building() ||
        !GH::Planet::CanMelee(Walker->HeldItem()) ||
        !Walker->IsLocallyControlled() || Walker->Health() <= 0)
    {
        CancelMelee();
        return;
    }
    const auto View = Walker->Actions().View();
    if (!Melee.Reconcile(View.Frame.PressId, View.HeldMs)) return;
    // 同一步先让移动组件处理翻滚、滑铲。等待专服打断原按压，预测移动不能主动取消它。
    if (Walker->GetTraversal() != EGHTraversal::None) return;
    if (Walker->HasPendingRoll() || (SlideInputFrame == GFrameCounter &&
        Walker->GetCharacterMovement()->bWantsToCrouch && !Walker->bIsCrouched)) return;
    Melee.Flush([this] { Walker->Actions().Input(EGHMotion::Dash); }, [this](int32 Id)
    {
        if (auto* Journal = Player->FindComponentByClass<UGHJourney>())
            Journal->Send(EGHAction::ReleaseCharge, Id);
    });
}
