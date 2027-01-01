#include "UI/Surface/SGHPlanetView.h"
#include "Planet/GHPlanetCatalog.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHMeleeContact.h"
#include "Combat/GHCombatTarget.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"

bool SGHPlanetView::CanAttackWithPointer() const
{
    if (!Camera.OnSurface() || Modes.Building() || !Walker.IsValid() || !Player.IsValid()) return false;
    return HasAimWeapon() || (IsMouseLook() && GH::Planet::CanMelee(Walker->HeldItem()));
}

void SGHPlanetView::BeginAttack()
{
    if (Melee.PendingRelease()) UpdateMelee();
    if (Melee.HasRequest() || Walker->Health() <= 0 || Walker->GetTraversal() != EGHTraversal::None)
        return;
    const auto& World = *Walker->GetWorld();
    if (GH::Planet::Protected(World, Walker->GetActorLocation()) ||
        (Walker->HeldItem() == EGHHeldItem::BlockGun && !GH::Planet::CanBuild(World)))
    {
        Walker->ShowToolFeedback(false, INVTEXT("此处不能攻击或破坏"), 1.5);
        return;
    }
    // 试射枪由建筑射线采样世界点，随构件编号提交 Request.Hit，专服再复核遮挡和版本。
    if (Walker->HeldItem() == EGHHeldItem::BlockGun)
    {
        if (Walker->Actions().Allows(EGHMotion::Tool)) ApplyTool(AimPoint());
        return;
    }
    if (Walker->HeldItem() == EGHHeldItem::Firearm)
    {
        if (const auto Point = RangedAimPoint()) Walker->Ranged()->UseFirearm(*Point);
        return;
    }
    if (Walker->HeldItem() == EGHHeldItem::Bow)
    {
        if (!Walker->Ranged() || Bow.Held() || Bow.Pending()) return;
        auto& Ranged = *Walker->Ranged();
        if (Ranged.BowCooldown() > 0.)
            Bow.Queue({Walker->Actions().Life(),Walker->SeatRevision(),IsMouseLook(),{}});
        else
        {
            const auto Point = RangedAimPoint();
            if (!Point || !Ranged.BeginBow(Ranged.ShotDirection(*Point))) return;
            BowSound(EBowSound::Draw);
        }
        Bow.Press();
        return;
    }
    if (Melee.IsHeld() || GuardActor.Control || !Walker->IsLocallyControlled() || Walker->IsMounted())
        return;
    // 右键已松开就能立刻按剑击，不能等松防回包才开始计时。练习格挡仍需走完。
    const auto Frame = Walker->Actions().View().Frame;
    if (Frame.Motion == EGHMotion::Guard && (!Frame.bSword || Frame.WeaponEntry != Walker->Hands().HeldEntry()))
        return;
    MeleeNoticeUntil = 0.;
    auto* Journal = Player->FindComponentByClass<UGHJourney>();
    // 剑击由专服在挥剑时找目标，只有空手在按下时绑定目标。
    AActor* Target = nullptr;
    if (Journal && Walker->HeldItem() != EGHHeldItem::Sword)
    {
        // 锁定距离大于可攻击距离，够不到时照常空挥。
        Target = LockedTarget.Get();
        if (!LockedEncounter)
            Target = GH::Melee::SelectTarget(*Walker.Get());
        else
        {
            const auto* Receiver = GH::Combat::Eligible(Target,*Walker.Get());
            if (!Receiver || Receiver->Encounter() != LockedEncounter || !Receiver->CanReach(*Walker.Get())) Target = nullptr;
        }
    }
    Melee.Press([Journal, Target] { return Journal ? Journal->Send(EGHAction::Charge, 0, Target) : 0; });
}

void SGHPlanetView::EndAttack(bool bValidAim)
{
    if (Bow.Held())
    {
        if (!bValidAim || Walker->HeldItem() != EGHHeldItem::Bow) return CancelBowInput();
        const auto Point = RangedAimPoint();
        if (!Point) return CancelBowInput();
        Bow.Release(*Point);
        if (!Bow.Pending()) ReleaseArrow(*Point);
        return;
    }

    if (!Melee.Release()) return;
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
}

FReply SGHPlanetView::ReloadWeapon()
{
    if (Walker->Ranged() && GH::Planet::IsRanged(Walker->HeldItem()))
        Walker->Ranged()->Reload();
    else if (UsingBlockGun())
    {
        BlockGun.SwitchMode();
        ClearBuildPreview();
        PointerInput.CancelClick();
    }
    else return FReply::Unhandled();
    return FReply::Handled();
}

void SGHPlanetView::UpdateCombatInput()
{
    UpdateCombatFocus();
    if (bAiming && (!IsMouseLook() || !HasAimWeapon())) SetAim(false);
    if (Melee.HasRequest()) UpdateMelee();
    RangedTarget.Reset();
    bOutsideBowSeat = false;
    if (Bow.Held() && (!HasAimWeapon() || Walker->HeldItem() != EGHHeldItem::Bow ||
        (!Bow.Pending() && !Walker->IsDrawingBow()) || !HasMouseCapture()))
        CancelBowInput();
    if (Bow.Pending()) UpdateQueuedBow();
}

void SGHPlanetView::UpdateAimFeedback(float DeltaSeconds)
{
    // 相机更新后只采样一次，瞄准同步、准星和目标标签共享结果。按下和松开仍即时采样。
    const auto HeldItem = Walker->HeldItem();
    if (GH::Planet::IsRanged(HeldItem) && HasRangedAimPoint())
    {
        auto& Ranged = *Walker->Ranged();
        AActor* Target = nullptr;
        const auto Point = RangedAimPoint(&Target);
        const FVector Direction = Point ? Ranged.ShotDirection(*Point) : FVector::ZeroVector;
        bOutsideBowSeat = HeldItem == EGHHeldItem::Bow && Walker->IsMounted() && !Walker->Mount()->AllowsBow(Direction);
        if (!bOutsideBowSeat) RangedTarget = Target;
        if (HeldItem == EGHHeldItem::Firearm)
            Ranged.AimFirearm(bAiming ? Direction : FVector::ZeroVector);
        else if (!Bow.Pending() || !Bow.Pending()->Request)
        {
            Ranged.PreviewBow(Point, float(Camera.AimWeight()));
            if (Bow.Held()) Ranged.AimBow(Direction);
        }
    }
    RangedFlash = FMath::Max(0.f, RangedFlash - DeltaSeconds);
    if (auto* FX = Walker->GetWorld()->GetSubsystem<UGHImpactRouter>())
    {
        // 箭可能在换枪后才命中，以服务端回执区分来源，锁定本次提示的时长。
        const auto Hints = FX->TakeAimHints(*Walker.Get());
        if (Hints.bArrow) BowSound(EBowSound::Hit);
        if (Hints.bArrow || Hints.bFirearm)
        {
            const auto Id = Hints.bFirearm ? EGHParam::FirearmHitMs : EGHParam::BowHitMs;
            RangedFlash = RangedFlashDuration = float(GH::Debug::Read(Walker->GetWorld(),Id) * .001);
        }
        if (Hints.bTooFar) NotifyMelee(INVTEXT("靠近后出招"));
    }
}

bool SGHPlanetView::HasAimWeapon() const
{
    if (!Walker.IsValid() || Modes.Building() || Modes.CampOpen() || BlueprintControlsInput()) return false;
    // 只有明确支持过肩瞄准的武器才启用变焦、瞄准灵敏度和射击准星。
    const auto Item = Walker->HeldItem();
    return (Walker->Ranged() && GH::Planet::IsRanged(Item)) || (Walker->Construction() && Item == EGHHeldItem::BlockGun);
}

bool SGHPlanetView::UsingBlockGun() const
{
    return !Modes.BagOpen() && HasAimWeapon() && Walker->HeldItem() == EGHHeldItem::BlockGun;
}

void SGHPlanetView::SetAim(bool bEnable)
{
    bAiming = bEnable && HasAimWeapon();
    if (Walker.IsValid())
    {
        // 防御和锁定仍可面向目标侧移，镜头不进入瞄准状态。
        Walker->SetAiming(bAiming || bGuardConfirmed || LockedTarget.IsValid());
        if (!bAiming && Walker->Ranged())
        {
            Walker->Ranged()->PreviewBow({}, 0.f);
            Walker->Ranged()->AimFirearm(FVector::ZeroVector);
        }
    }
}

void SGHPlanetView::CancelAttacks(GH::Planet::EInputLoss Reason)
{
    const GH::Planet::FAttackInput Input{Melee.IsHeld(), Bow.Held(), Bow.ReleasedFreeArrow()};
    if (Input.CancelBow(Reason)) CancelBowInput();
    if (Input.CancelMelee(Reason)) CancelMelee();
}

TOptional<FVector> SGHPlanetView::RangedAimPoint(AActor** OutHit) const
{
    FVector Eye, Aim;
    if (!Walker.IsValid() || !Walker->Ranged() || !Player.IsValid() || !AimRay(AimPoint(), Eye, Aim)) return {};
    return Walker->Ranged()->ResolveSightPoint(Eye, Aim, OutHit);
}

void SGHPlanetView::CancelBowInput()
{
    Bow.Reset();
    if (Walker.IsValid() && Walker->Ranged()) Walker->Ranged()->CancelBow();
}

void SGHPlanetView::ReleaseArrow(FVector TargetPoint)
{
    if (!Walker->IsDrawingBow()) return;
    auto& Ranged = *Walker->Ranged();
    if (Ranged.BowDrawWait() > 0.)
    {
        // 已松手的点射仍要完成本次起拉，不能套用到换装后新开的弓上。
        Ranged.PreviewBow(TargetPoint, float(Camera.AimWeight()));
        Ranged.AimBow(Ranged.ShotDirection(TargetPoint));
        if (!Ranged.DrawingBow()) return;
        Bow.Queue({Walker->Actions().Life(),Walker->SeatRevision(),UsesLookCamera(),
            TargetPoint,Ranged.BowRequest()});
        return;
    }
    Ranged.ReleaseBowAt(TargetPoint);
    if (Ranged.BowCooldown() > 0.) BowSound(EBowSound::Release);
}

void SGHPlanetView::UpdateQueuedBow()
{
    const auto& Shot = *Bow.Pending();
    // 只保留下一箭。切换装备、上下车、翻滚或失焦后不能补射。
    if (!HasAimWeapon() || Walker->HeldItem() != EGHHeldItem::Bow || Walker->Health() <= 0 ||
        Walker->GetTraversal() != EGHTraversal::None || Walker->Actions().Life() != Shot.Life ||
        Walker->SeatRevision() != Shot.Seat || UsesLookCamera() != Shot.bLook)
        return CancelBowInput();
    auto& Ranged = *Walker->Ranged();
    if (Shot.Request)
    {
        if (Shot.Request != Ranged.BowRequest())
        {
            Bow.Take();
            return;
        }
        if (Ranged.BowDrawWait() > 0.)
        {
            // 点射已松手。弓上搭的箭也要从移动后的握点朝向原世界点。
            Ranged.PreviewBow(Shot.ReleasedPoint, float(Camera.AimWeight()));
            Ranged.AimBow(Ranged.ShotDirection(*Shot.ReleasedPoint));
            return;
        }
        ReleaseArrow(*Bow.Take());
        return;
    }
    if (Ranged.BowCooldown() > 0.) return;
    const auto ReleasedPoint = Bow.Take();
    // 仍按住时才重新取准星，已经松手的下一箭沿用松手时的世界点。
    const auto Point = ReleasedPoint ? ReleasedPoint : RangedAimPoint();
    if (!Point || !Ranged.BeginBow(Ranged.ShotDirection(*Point))) return CancelBowInput();
    BowSound(EBowSound::Draw);
    if (ReleasedPoint) ReleaseArrow(*ReleasedPoint);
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
    if (Walker->HasPendingRoll() || (Walk.SlideInputFrame == GFrameCounter &&
        Walker->GetCharacterMovement()->bWantsToCrouch && !Walker->bIsCrouched)) return;
    Melee.Flush([this](int32 SkillId) { Walker->Actions().Input(EGHMotion::Dash, SkillId); }, [this](int32 Id)
    {
        if (auto* Journal = Player->FindComponentByClass<UGHJourney>())
            Journal->Send(EGHAction::ReleaseCharge, Id);
    });
}
