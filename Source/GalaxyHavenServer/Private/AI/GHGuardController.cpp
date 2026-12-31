#include "AI/GHGuardController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

void AGHGuardController::OnPossess(APawn* InPawn)
{
    Super::OnPossess(InPawn);
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (Fighter && Fighter->AuthorizeCombatAI(*this, DashSkill))
        Fighter->Hands().EquipMelee(GH::Pack::EEntry::Sword);
}

void AGHGuardController::Decide()
{
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (!IsValid(Fighter) || !Fighter->IsCombatAI() || Fighter->Health() <= 0) return;
    GH::Combat::PrepareSight(*GetWorld());
    if (!IsValid(Fighter) || GetPawn() != Fighter || !Fighter->IsCombatAI()) return;
    auto* Beast = Cast<AGHWildBeast>(GH::Melee::SelectTarget(*Fighter));
    auto& Moves = Fighter->Actions();
    const bool bIncoming = Beast && Beast->Phase() == EGHWildPhase::Windup &&
        Beast->FocusedOn(Fighter, Moves.Life());
    const bool bSword = Fighter->HeldItem() == EGHHeldItem::Sword;
    Moves.SetSwordGuard(bIncoming && bSword, Moves.Life());
    if (!Beast) return;
    if (!bIncoming) Moves.TryAIStrike(*Beast);
    else if (!bSword) Fighter->TryDash(DashSkill);
}
