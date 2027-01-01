#include "AI/GHGuardController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Combat/GHCombatTarget.h"

void AGHGuardController::OnPossess(APawn* InPawn)
{
    Super::OnPossess(InPawn);
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (Fighter && Fighter->AuthorizeCombatAI(*this, DashSkill))
        Fighter->Hands().EquipLoadout(GH::Pack::EEntry(MeleeEntry), WearEntries);
}

bool AGHGuardController::TryDash(const FGHActorAuthority& Source, const AActor& Threat)
{
    auto* Fighter = Source.Current();
    if (!DashSkill || !Fighter || Fighter->GetController() != this) return false;
    const auto* Skill = GH::Skills::Resolve(GetWorld(), DashSkill);
    return Skill && Fighter->TryDash(Source, *Skill, nullptr, Fighter->GetActorLocation() - Threat.GetActorLocation());
}

void AGHGuardController::Decide()
{
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (!IsValid(Fighter) || !Fighter->IsCombatAI() || Fighter->Health() <= 0) return;
    const FGHActorAuthority Source(*Fighter);
    GH::Combat::PrepareSight(*GetWorld());
    if (Source.Current() != Fighter || !Fighter->IsCombatAI()) return;
    auto& Moves = Fighter->Actions();
    const bool bSword = Fighter->HeldItem() == EGHHeldItem::Sword;
    auto* Threat = bSword || DashSkill ? GH::Combat::IncomingBite(*Fighter) : nullptr;
    if (Source.Current() != Fighter) return;
    Moves.SetSwordGuard(bSword && Threat, Moves.Life(), Threat);
    if (Threat)
    {
        if (!bSword) TryDash(Source, *Threat);
        return;
    }

    auto* Target = GH::Melee::SelectTarget(*Fighter);
    if (!Target || Source.Current() != Fighter) return;
    if (Moves.Current() == EGHMotion::Idle) GH::Melee::FaceTarget(*Fighter, *Target);
    Moves.TryAIStrike(*Target);
}
