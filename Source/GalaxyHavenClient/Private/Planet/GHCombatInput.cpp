#include "Planet/SGHPlanetView.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"

void SGHPlanetView::UpdateCombatInput()
{
    UpdateCombatFocus();
    if (bAiming && (!IsMouseLook() || !HasAimWeapon())) SetAim(false);
    if (Melee.HasRequest()) UpdateMelee();
    BowTarget.Reset();
    bOutsideBowSeat = false;
    if (bBowHeld && (!HasAimWeapon() || (!QueuedBow && !Walker->Hands().DrawingBow()) || !HasMouseCapture()))
        CancelBowInput();
    if (QueuedBow) UpdateQueuedBow();
}

void SGHPlanetView::UpdateAimFeedback(float DeltaSeconds)
{
    // 相机更新后只采样一次，瞄准同步、准星和目标标签共享结果。按下和松开仍即时采样。
    const auto HeldItem = Walker->HeldItem();
    if (GH::Planet::IsRanged(HeldItem) && ((IsMouseLook() && !bBuilding) || HasFreeAimPoint()))
    {
        AGHBeast* Target = nullptr;
        FVector Point = FVector::ZeroVector;
        const FVector Direction = BowAim(&Target, &Point);
        const auto& Seat = Walker->Mount();
        bOutsideBowSeat = Seat.IsMounted() && !Seat.AllowsBow(Direction);
        if (!bOutsideBowSeat) BowTarget = Target;
        if (HeldItem == EGHHeldItem::Firearm)
            Walker->Hands().AimFirearm(bAiming ? Direction : FVector::ZeroVector);
        else Walker->Hands().PreviewBow(Direction, float(AimAlpha), Point);
        if (bBowHeld) Walker->Hands().AimBow(Direction);
    }
    RangedFlash = FMath::Max(0.f, RangedFlash - DeltaSeconds);
    if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>())
    {
        FX->AllowCamera(IsMouseLook() && !bAiming && !bBuilding && !bBowHeld && HasKeyboardFocus());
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
    if (!Walker.IsValid() || bBuilding || bCampOpen || BlueprintActive()) return false;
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
            Walker->Hands().PreviewBow(FVector::ZeroVector, 0.f);
            Walker->Hands().AimFirearm(FVector::ZeroVector);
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
    return Walker->Hands().SightDirection(Eye, Aim, OutHit, OutPoint);
}

void SGHPlanetView::CancelBowInput()
{
    QueuedBow.Reset();
    bBowHeld = false;
    if (Walker.IsValid()) Walker->Hands().CancelBow();
}

void SGHPlanetView::ReleaseArrow(FVector Direction)
{
    auto& Hands = Walker->Hands();
    if (!Hands.DrawingBow()) return;
    if (Hands.BowDrawWait() > 0.)
    {
        // 已松手的点射仍要完成本次起拉，不能套用到换装后新开的弓上。
        Hands.AimBow(Direction);
        if (!Hands.DrawingBow()) return;
        QueuedBow = FQueuedBow{Walker->Actions().Life(),Walker->Mount().SeatRevision(),UsesLookCamera(),
            Direction,Hands.BowRequest()};
        return;
    }
    Hands.ReleaseBow(Direction);
    if (Hands.BowCooldown() > 0.) BowSound(EBowSound::Release);
}

void SGHPlanetView::UpdateQueuedBow()
{
    // 只保留下一箭。切换装备、上下车、翻滚或失焦后不能补射。
    if (!HasAimWeapon() || Walker->HeldItem() != EGHHeldItem::Bow || Walker->Health() <= 0 ||
        Walker->GetTraversal() != EGHTraversal::None || Walker->Actions().Life() != QueuedBow->Life ||
        Walker->Mount().SeatRevision() != QueuedBow->Seat || UsesLookCamera() != QueuedBow->bLook)
        return CancelBowInput();
    auto& Hands = Walker->Hands();
    if (QueuedBow->Request)
    {
        if (QueuedBow->Request != Hands.BowRequest())
        {
            QueuedBow.Reset();
            return;
        }
        if (Hands.BowDrawWait() > 0.) return;
        const FVector Direction = *QueuedBow->ReleasedAim;
        QueuedBow.Reset();
        ReleaseArrow(Direction);
        return;
    }
    if (Hands.BowCooldown() > 0.) return;
    const auto ReleasedAim = QueuedBow->ReleasedAim;
    QueuedBow.Reset();
    // 点射沿用松手时的方向，仍按住则从冷却结束时起算拉弓时间。
    const FVector Direction = ReleasedAim ? *ReleasedAim : BowAim();
    if (!Hands.BeginBow(Direction)) return CancelBowInput();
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
    if (!Walker.IsValid() || !Player.IsValid() || !UsesLookCamera() || bBuilding ||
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
