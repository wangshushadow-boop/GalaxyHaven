#include "AI/GHGuardController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetFrame.h"
#include "Combat/GHCombatTarget.h"

void AGHGuardController::OnPossess(APawn* InPawn)
{
    Super::OnPossess(InPawn);
    auto* Fighter = GetPawn<AGHPlanetCharacter>();
    if (Fighter && Fighter->AuthorizeCombatAI(*this, DashSkill))
        Fighter->Hands().EquipMelee(GH::Pack::EEntry(MeleeEntry));
}

bool AGHGuardController::TryDash(const FGHActorAuthority& Source)
{
    auto* Fighter = Source.Current();
    if (!DashSkill || !Fighter || Fighter->GetController() != this) return false;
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
    const bool bEvade = bIncoming && !bSword && DashSkill;
    const auto Motion = Moves.Current();
    if (Motion == EGHMotion::Idle || Motion == EGHMotion::Guard)
    {
        // 在行星切面内正对来敌，空手疾步朝反方向躲避。挥击中不改变本刀朝向。
        const FVector Here = Fighter->GetActorLocation();
        const FVector Up = GH::Planet::FrameFor(GetWorld()).UpAt(Here);
        const FVector To = FVector::VectorPlaneProject(Beast->GetActorLocation() - Here, Up);
        if (Up.IsNormalized() && !To.IsNearlyZero())
            Fighter->SetActorRotation(FRotationMatrix::MakeFromZX(Up, bEvade ? -To : To).ToQuat());
    }
    if (bEvade) TryDash(Source);
    else if (!bIncoming || !bSword) Moves.TryAIStrike(*Beast);
}
