#include "Planet/GHCombat.h"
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

using GH::Planet::FCombat;

bool FCombat::CanAttackWithPointer() const
{
    if (!View.Camera.OnSurface() || View.Modes.Building() || !Walker() || !Player()) return false;
    return HasAimWeapon() || (View.IsMouseLook() && GH::Planet::CanMelee(Walker()->HeldItem()));
}

void FCombat::BeginAttack()
{
    if (Melee.PendingRelease()) UpdateMelee();
    if (Melee.HasRequest() || Walker()->Health() <= 0 || Walker()->GetTraversal() != EGHTraversal::None)
        return;
    const auto& World = *Walker()->GetWorld();
    if (GH::Planet::Protected(World, Walker()->GetActorLocation()) ||
        (Walker()->HeldItem() == EGHHeldItem::BlockGun && !GH::Planet::CanBuild(World)))
    {
        Walker()->ShowToolFeedback(false, INVTEXT("此处不能攻击或破坏"), 1.5);
        return;
    }
    // 试射枪由建筑射线采样世界点，随构件编号提交 Request.Hit，专服再复核遮挡和版本。
    if (Walker()->HeldItem() == EGHHeldItem::BlockGun)
    {
        if (Walker()->Actions().Allows(EGHMotion::Tool)) View.ApplyTool(View.AimPoint());
        return;
    }
    if (Walker()->HeldItem() == EGHHeldItem::Firearm)
    {
        if (const auto Point = RangedAimPoint()) Walker()->Ranged().UseFirearm(*Point);
        return;
    }
    if (Walker()->HeldItem() == EGHHeldItem::Bow)
    {
        if (Bow.Held() || Bow.Pending()) return;
        auto& Ranged = Walker()->Ranged();
        if (Ranged.BowCooldown() > 0.)
            Bow.Queue({Walker()->Actions().Life(),Walker()->Mount().SeatRevision(),View.IsMouseLook(),{}});
        else
        {
            const auto Point = RangedAimPoint();
            if (!Point || !Ranged.BeginBow(Ranged.ShotDirection(*Point))) return;
            BowSound(EBowSound::Draw);
        }
        Bow.Press();
        return;
    }
    if (Melee.IsHeld() || GuardActor.Control || !Walker()->IsLocallyControlled() || Walker()->Mount().IsMounted())
        return;
    // 右键已松开就能立刻按剑击，不能等松防回包才开始计时。练习格挡仍需走完。
    const auto Frame = Walker()->Actions().View().Frame;
    if (Frame.Motion == EGHMotion::Guard && (!Frame.bSword || Frame.WeaponEntry != Walker()->Hands().HeldEntry()))
        return;
    MeleeNoticeUntil = 0.;
    auto* Journal = Player()->FindComponentByClass<UGHJourney>();
    // 剑击由专服在挥剑时找目标，只有空手在按下时绑定目标。
    AActor* Target = nullptr;
    if (Journal && Walker()->HeldItem() != EGHHeldItem::Sword)
    {
        // 锁定距离大于可攻击距离，够不到时照常空挥。
        Target = LockedTarget.Get();
        if (!LockedEncounter)
            Target = GH::Melee::SelectTarget(*Walker());
        else
        {
            const auto* Receiver = GH::Combat::Eligible(Target,*Walker());
            if (!Receiver || Receiver->Encounter() != LockedEncounter || !Receiver->CanReach(*Walker())) Target = nullptr;
        }
    }
    Melee.Press([Journal, Target] { return Journal ? Journal->Send(EGHAction::Charge, 0, Target) : 0; });
}

void FCombat::EndAttack(bool bValidAim)
{
    if (Bow.Held())
    {
        if (!bValidAim || Walker()->HeldItem() != EGHHeldItem::Bow) return CancelBow();
        const auto Point = RangedAimPoint();
        if (!Point) return CancelBow();
        Bow.Release(*Point);
        if (!Bow.Pending()) ReleaseArrow(*Point);
        return;
    }

    if (!Melee.Release()) return;
    // 等同批 Ctrl、滑铲和疾步输入到齐，在发包前处理松键。只等 Slate 的绘制更新会在低帧时多蓄一帧。
    if (Melee.PendingRelease() && !ReleaseTick.IsValid())
    {
        ReleaseTick = FWorldDelegates::OnWorldTickStart.AddSPLambda(View.AsShared(),
            [this](UWorld* World, ELevelTick, float)
            {
                if (Walker() && Walker()->GetWorld() != World) return;
                FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
                ReleaseTick.Reset();
                if (Melee.PendingRelease()) UpdateMelee();
            });
    }
}

FReply FCombat::ReloadWeapon()
{
    if (GH::Planet::IsRanged(Walker()->HeldItem()))
        Walker()->Ranged().Reload();
    else if (UsingBlockGun())
    {
        View.BlockGun.SwitchMode();
        View.ClearBuildPreview();
        View.PointerInput.CancelClick();
    }
    else return FReply::Unhandled();
    return FReply::Handled();
}

void FCombat::Update()
{
    UpdateFocus();
    if (bAiming && (!View.IsMouseLook() || !HasAimWeapon())) SetAim(false);
    if (Melee.HasRequest()) UpdateMelee();
    RangedTarget.Reset();
    bOutsideBowSeat = false;
    if (Bow.Held() && (!HasAimWeapon() || Walker()->HeldItem() != EGHHeldItem::Bow ||
        (!Bow.Pending() && !Walker()->Ranged().DrawingBow()) || !View.HasMouseCapture()))
        CancelBow();
    if (Bow.Pending()) UpdateQueuedBow();
}

void FCombat::UpdateAimFeedback(float DeltaSeconds)
{
    // 相机更新后只采样一次，瞄准同步、准星和目标标签共享结果。按下和松开仍即时采样。
    const auto HeldItem = Walker()->HeldItem();
    auto& Ranged = Walker()->Ranged();
    if (GH::Planet::IsRanged(HeldItem) && View.HasRangedAimPoint())
    {
        AActor* Target = nullptr;
        const auto Point = RangedAimPoint(&Target);
        const FVector Direction = Point ? Ranged.ShotDirection(*Point) : FVector::ZeroVector;
        const auto& Seat = Walker()->Mount();
        bOutsideBowSeat = HeldItem == EGHHeldItem::Bow && Seat.IsMounted() && !Seat.AllowsBow(Direction);
        if (!bOutsideBowSeat) RangedTarget = Target;
        if (HeldItem == EGHHeldItem::Firearm)
            Ranged.AimFirearm(bAiming ? Direction : FVector::ZeroVector);
        else if (!Bow.Pending() || !Bow.Pending()->Request)
        {
            Ranged.PreviewBow(Point, float(View.Camera.AimWeight()));
            if (Bow.Held()) Ranged.AimBow(Direction);
        }
    }
    RangedFlash = FMath::Max(0.f, RangedFlash - DeltaSeconds);
    if (auto* FX = Walker()->GetWorld()->GetSubsystem<UGHImpactRouter>())
    {
        // 箭可能在换枪后才命中，以服务端回执区分来源，锁定本次提示的时长。
        const auto Hints = FX->TakeAimHints(*Walker());
        if (Hints.bArrow) BowSound(EBowSound::Hit);
        if (Hints.bArrow || Hints.bFirearm)
        {
            const auto Id = Hints.bFirearm ? EGHParam::FirearmHitMs : EGHParam::BowHitMs;
            RangedFlash = RangedFlashDuration = float(GH::Debug::Read(Walker()->GetWorld(),Id) * .001);
        }
        if (Hints.bTooFar) Notify(INVTEXT("靠近后出招"));
    }
}

bool FCombat::HasAimWeapon() const
{
    if (!Walker() || View.Modes.Building() || View.Modes.CampOpen() || View.BlueprintControlsInput()) return false;
    // 只有明确支持过肩瞄准的武器才启用变焦、瞄准灵敏度和射击准星。
    const auto Item = Walker()->HeldItem();
    return GH::Planet::IsRanged(Item) || Item == EGHHeldItem::BlockGun;
}

bool FCombat::UsingBlockGun() const
{
    return !View.Modes.BagOpen() && HasAimWeapon() && Walker()->HeldItem() == EGHHeldItem::BlockGun;
}

void FCombat::SetAim(bool bEnable)
{
    bAiming = bEnable && HasAimWeapon();
    if (Walker())
    {
        // 防御和锁定仍可面向目标侧移，镜头不进入瞄准状态。
        Walker()->SetAiming(bAiming || bGuardConfirmed || LockedTarget.IsValid());
        if (!bAiming)
        {
            Walker()->Ranged().PreviewBow({}, 0.f);
            Walker()->Ranged().AimFirearm(FVector::ZeroVector);
        }
    }
}

void FCombat::CancelAttacks(GH::Planet::EInputLoss Reason)
{
    const GH::Planet::FAttackInput Input{Melee.IsHeld(), Bow.Held(), Bow.ReleasedFreeArrow()};
    if (Input.CancelBow(Reason)) CancelBow();
    if (Input.CancelMelee(Reason)) CancelMelee();
}

TOptional<FVector> FCombat::RangedAimPoint(AActor** OutHit) const
{
    FVector Eye, Aim;
    if (!Walker() || !Player() || !View.AimRay(View.AimPoint(), Eye, Aim)) return {};
    return Walker()->Ranged().ResolveSightPoint(Eye, Aim, OutHit);
}

void FCombat::CancelBow()
{
    Bow.Reset();
    if (Walker()) Walker()->Ranged().CancelBow();
}

void FCombat::ReleaseArrow(FVector TargetPoint)
{
    auto& Ranged = Walker()->Ranged();
    if (!Ranged.DrawingBow()) return;
    if (Ranged.BowDrawWait() > 0.)
    {
        // 已松手的点射仍要完成本次起拉，不能套用到换装后新开的弓上。
        Ranged.PreviewBow(TargetPoint, float(View.Camera.AimWeight()));
        Ranged.AimBow(Ranged.ShotDirection(TargetPoint));
        if (!Ranged.DrawingBow()) return;
        Bow.Queue({Walker()->Actions().Life(),Walker()->Mount().SeatRevision(),View.UsesLookCamera(),
            TargetPoint,Ranged.BowRequest()});
        return;
    }
    Ranged.ReleaseBowAt(TargetPoint);
    if (Ranged.BowCooldown() > 0.) BowSound(EBowSound::Release);
}

void FCombat::UpdateQueuedBow()
{
    const auto& Shot = *Bow.Pending();
    // 只保留下一箭。切换装备、上下车、翻滚或失焦后不能补射。
    if (!HasAimWeapon() || Walker()->HeldItem() != EGHHeldItem::Bow || Walker()->Health() <= 0 ||
        Walker()->GetTraversal() != EGHTraversal::None || Walker()->Actions().Life() != Shot.Life ||
        Walker()->Mount().SeatRevision() != Shot.Seat || View.UsesLookCamera() != Shot.bLook)
        return CancelBow();
    auto& Ranged = Walker()->Ranged();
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
            Ranged.PreviewBow(Shot.ReleasedPoint, float(View.Camera.AimWeight()));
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
    if (!Point || !Ranged.BeginBow(Ranged.ShotDirection(*Point))) return CancelBow();
    BowSound(EBowSound::Draw);
    if (ReleasedPoint) ReleaseArrow(*ReleasedPoint);
}

void FCombat::CancelMelee()
{
    if (Walker()) Walker()->Actions().CancelLocalMelee();
    Melee.Reset();
    MeleeNoticeUntil = 0.;
}

void FCombat::Notify(const FText& Notice)
{
    MeleeNotice = Notice;
    MeleeNoticeUntil = FPlatformTime::Seconds() + .001 * GH::Debug::Read(Walker()->GetWorld(), EGHParam::MeleeNoticeMs);
}

void FCombat::UpdateMelee()
{
    if (!Walker() || !Player() || !View.UsesLookCamera() || View.Modes.Building() ||
        !GH::Planet::CanMelee(Walker()->HeldItem()) ||
        !Walker()->IsLocallyControlled() || Walker()->Health() <= 0)
    {
        CancelMelee();
        return;
    }
    const auto Action = Walker()->Actions().View();
    if (!Melee.Reconcile(Action.Frame.PressId, Action.HeldMs)) return;
    // 同一步先让移动组件处理翻滚、滑铲。等待专服打断原按压，预测移动不能主动取消它。
    if (Walker()->GetTraversal() != EGHTraversal::None) return;
    if (Walker()->HasPendingRoll() || (View.Walk.SlideInputFrame == GFrameCounter &&
        Walker()->GetCharacterMovement()->bWantsToCrouch && !Walker()->bIsCrouched)) return;
    Melee.Flush([this](int32 SkillId) { Walker()->Actions().Input(EGHMotion::Dash, SkillId); }, [this](int32 Id)
    {
        if (auto* Journal = Player()->FindComponentByClass<UGHJourney>())
            Journal->Send(EGHAction::ReleaseCharge, Id);
    });
}

FCombat::~FCombat()
{
    FWorldDelegates::OnWorldTickStart.Remove(ReleaseTick);
}

AGHPlanetCharacter* FCombat::Walker() const { return View.Walker.Get(); }
APlayerController* FCombat::Player() const { return View.Player.Get(); }
