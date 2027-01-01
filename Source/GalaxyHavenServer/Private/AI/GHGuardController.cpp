#include "AI/GHGuardController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHCombatTarget.h"

void AGHGuardController::OnPossess(APawn* InPawn)
{
    Super::OnPossess(InPawn);
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (Fighter && Fighter->AuthorizeCombatAI(*this, DashSkill))
        Fighter->Hands().EquipMelee(GH::Pack::EEntry::Sword);
}

bool AGHGuardController::TryDash(const FGHActorAuthority& Source)
{
    auto* Fighter = Source.Current();
    if (!Fighter || Fighter->GetController() != this) return false;
    const auto* Skill = GH::Skills::Resolve(GetWorld(), DashSkill);
    return Skill && Fighter->TryDash(Source, *Skill);
}

void AGHGuardController::Decide()
{
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (!IsValid(Fighter) || !Fighter->IsCombatAI() || Fighter->Health() <= 0) return;
    const FGHActorAuthority Source(*Fighter);
    GH::Combat::PrepareSight(*GetWorld());
    if (Source.Current() != Fighter || !Fighter->IsCombatAI()) return;
    auto* Beast = GH::Melee::SelectTarget(*Fighter);
    if (Source.Current() != Fighter) return;
    auto& Moves = Fighter->Actions();
    const bool bIncoming = GH::Combat::IsWindingUpOn(Beast, *Fighter);
    const bool bSword = Fighter->HeldItem() == EGHHeldItem::Sword;
    Moves.SetSwordGuard(bIncoming && bSword, Moves.Life(), Beast);
    if (!Beast) return;
    if (!bIncoming) Moves.TryAIStrike(*Beast);
    else if (!bSword) TryDash(Source);
}
