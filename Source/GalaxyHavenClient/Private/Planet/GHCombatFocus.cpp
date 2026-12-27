#include "Planet/SGHPlanetView.h"
#include "Combat/GHTrainingBeast.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

namespace
{
    // 索敌沿用近处威胁的显示范围，不扩大近战授权距离。
    constexpr double FocusRangeCm = 1600.;

    bool CanFocusBeast(const AGHPlanetCharacter& Pawn, const AGHBeast* Beast)
    {
        return IsValid(Beast) && Beast->Health() > 0 && Beast->HasSight(Pawn,FocusRangeCm);
    }

    bool CanLockOn(const AGHPlanetCharacter& Pawn)
    {
        return Pawn.IsLocallyControlled() && Pawn.Health() > 0 && !Pawn.Mount().IsMounted() &&
            (GH::Planet::CanMelee(Pawn.HeldItem()) || GH::Planet::IsRanged(Pawn.HeldItem()));
    }
}

void SGHPlanetView::SetSwordGuard(bool bRaised)
{
    if (bRaised == (GuardLife != 0)) return;
    if (bRaised)
    {
        if (!Walker.IsValid() || !CanLockOn(*Walker.Get()) || Walker->HeldItem() != EGHHeldItem::Sword ||
            Walker->GetTraversal() != EGHTraversal::None) return;
        GuardLife = Walker->Actions().Life();
        GuardEntry = Walker->Hands().HeldEntry();
        SendSwordGuard();
        return;
    }
    if (Walker.IsValid() && bGuardSent)
    {
        Walker->Actions().ServerSwordGuard(false,GuardLife);
        Walker->SetAiming(bAiming || LockedTarget.IsValid());
    }
    GuardLife = 0;
    bGuardSent = bGuardConfirmed = false;
}

void SGHPlanetView::SendSwordGuard()
{
    auto& Moves = Walker->Actions();
    // 松开左键和举剑走不同的可靠通道。等出刀回执，避免格挡先到专服吞掉本次攻击。
    if (Melee.PendingRelease() || Moves.IsPredicting()) return;
    const auto Frame = Moves.View().Frame;
    const bool bAttacking = Frame.bSword && (Frame.Motion == EGHMotion::Strike || Frame.Motion == EGHMotion::Heavy);
    // 长按左键还在蓄力时，保留右键意图，松手出刀后再交给专服。
    if (!bAttacking)
    {
        if (Melee.HasRequest()) return;
        if (Melee.IsHeld() || !Moves.Allows(EGHMotion::Guard)) return SetSwordGuard(false);
    }
    bGuardSent = true;
    Moves.ServerSwordGuard(true,GuardLife);
    if (!bAttacking) Walker->SetAiming(true);
}

void SGHPlanetView::SetCombatTarget(AGHBeast* Target)
{
    LockedTarget = Target;
    LockedEncounter = Target ? Target->Encounter() : 0;
    if (!Walker.IsValid()) return;
    // 只借用移动组件已有的朝向同步和侧移，不触发右键变焦。
    Walker->SetAiming(bAiming || bGuardConfirmed || Target != nullptr);
    if (Player.IsValid()) Player->SetControlRotation(CombatForward().Rotation());
}

FVector SGHPlanetView::CombatForward() const
{
    const auto* Target = LockedTarget.Get();
    if (!Target || !Walker.IsValid()) return Heading;
    const FVector Up = -Walker->GetCharacterMovement()->GetGravityDirection();
    return FVector::VectorPlaneProject(Target->GetActorLocation()-Walker->GetActorLocation(),Up)
        .GetSafeNormal(UE_SMALL_NUMBER,Heading);
}

bool SGHPlanetView::CycleCombatTarget()
{
    if (!bNetworkPlayer || !Walker.IsValid() || !Player.IsValid() || !IsMouseLook() ||
        Modes.Building() || BlueprintControlsInput() || !CanLockOn(*Walker.Get())) return false;
    TArray<AGHBeast*,TInlineAllocator<8>> Candidates;
    for (auto* Beast : TActorRange<AGHWildBeast>(Walker->GetWorld()))
        if (CanFocusBeast(*Walker.Get(),Beast)) Candidates.Add(Beast);
    if (const auto* Journal = Player->FindComponentByClass<UGHJourney>())
    {
        const auto* Camp = Journal->State().Camp.Get();
        if (IsValid(Camp) && CanFocusBeast(*Walker.Get(),Camp->Beast.Get())) Candidates.Add(Camp->Beast.Get());
    }
    if (Candidates.IsEmpty()) return false;

    // 首次选取视线前方的近敌。切换顺序按存活对象固定，镜头转动和敌人交错不会反复选回同一只。
    Candidates.Sort([](const AGHBeast& A, const AGHBeast& B){ return A.GetUniqueID() < B.GetUniqueID(); });
    const int32 Index = Candidates.IndexOfByKey(LockedTarget.Get());
    if (Index != INDEX_NONE)
    {
        SetCombatTarget(Candidates.Num() == 1 ? nullptr : Candidates[(Index+1)%Candidates.Num()]);
        return true;
    }
    AGHBeast* Best = nullptr;
    double BestScore = TNumericLimits<double>::Lowest();
    for (auto* Beast : Candidates)
    {
        const FVector Offset = Beast->GetActorLocation() - Walker->GetActorLocation();
        const double Distance = Offset.Size();
        const double Score = Heading.Dot(Offset.GetSafeNormal()) - Distance/FocusRangeCm;
        if (Score > BestScore)
        {
            BestScore = Score;
            Best = Beast;
        }
    }
    SetCombatTarget(Best);
    return true;
}

void SGHPlanetView::UpdateCombatFocus()
{
    if (!GuardLife && !LockedEncounter) return;
    const bool bCombat = Walker.IsValid() && UsesLookCamera() && !Modes.Building() && !BlueprintControlsInput() &&
        CanLockOn(*Walker.Get());
    if (GuardLife)
    {
        // 等专服确认首次举剑。破防或疾步打断之后，即使右键未松开也恢复普通输入。
        const auto Motion = bCombat ? Walker->Actions().Current() : EGHMotion::Idle;
        if (!bCombat || Walker->Hands().HeldEntry() != GuardEntry || Motion == EGHMotion::Dash ||
            GuardLife != Walker->Actions().Life() || Walker->GetTraversal() != EGHTraversal::None ||
            (bGuardConfirmed && Motion != EGHMotion::Guard))
            SetSwordGuard(false);
        else if (!bGuardSent) SendSwordGuard();
        else if (!bGuardConfirmed && Motion == EGHMotion::Guard)
        {
            bGuardConfirmed = true;
            Walker->SetAiming(true);
        }
    }

    const auto* Beast = LockedTarget.Get();
    if (LockedEncounter && (!bCombat || !Beast || Beast->Encounter() != LockedEncounter ||
        !CanFocusBeast(*Walker.Get(),Beast)))
        SetCombatTarget(nullptr);
}
