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
    bGuardConfirmed = false;
    if (!Walker.IsValid())
    {
        GuardLife = 0;
        return;
    }
    auto& Moves = Walker->Actions();
    if (bRaised && (Walker->HeldItem() != EGHHeldItem::Sword || bMeleeHeld || MeleeId ||
        !Moves.Allows(EGHMotion::Guard))) return;

    const int32 Life = bRaised ? Moves.Life() : GuardLife;
    GuardLife = bRaised ? Life : 0;
    Moves.ServerSwordGuard(bRaised,Life);
    Walker->SetAiming(bAiming || GuardLife || LockedTarget.IsValid());
}

void SGHPlanetView::SetCombatTarget(AGHBeast* Target)
{
    LockedTarget = Target;
    LockedEncounter = Target ? Target->Encounter() : 0;
    if (!Walker.IsValid()) return;
    // 只借用移动组件已有的朝向同步和侧移，不触发右键变焦。
    Walker->SetAiming(bAiming || GuardLife || Target != nullptr);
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
        bBuilding || BlueprintActive() || !CanLockOn(*Walker.Get())) return false;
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
    const bool bCombat = Walker.IsValid() && IsMouseLook() && !bBuilding && !BlueprintActive() &&
        CanLockOn(*Walker.Get());
    if (GuardLife)
    {
        // 等专服确认首次举剑。破防或疾步打断之后，即使右键未松开也恢复普通输入。
        const bool bGuarding = bCombat && Walker->Actions().Current() == EGHMotion::Guard;
        if (!bCombat || Walker->HeldItem() != EGHHeldItem::Sword ||
            GuardLife != Walker->Actions().Life() || Walker->GetTraversal() != EGHTraversal::None ||
            (bGuardConfirmed && !bGuarding))
            SetSwordGuard(false);
        else if (bGuarding) bGuardConfirmed = true;
    }

    const auto* Beast = LockedTarget.Get();
    if (LockedEncounter && (!bCombat || !Beast || Beast->Encounter() != LockedEncounter ||
        !CanFocusBeast(*Walker.Get(),Beast)))
        SetCombatTarget(nullptr);
}
