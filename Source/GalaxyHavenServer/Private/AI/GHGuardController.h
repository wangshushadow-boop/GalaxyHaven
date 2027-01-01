#pragma once

#include "AIController.h"
#include "Abilities/GHSkillCatalog.h"
#include "Inventory/GHItemTypes.h"
#include "GHGuardController.generated.h"

struct FGHActorAuthority;

// 供专服试验场显式使用，普通 NPC 与代工角色不会自动获得战斗授权。
UCLASS(Config=Game)
class AGHGuardController final : public AAIController
{
    GENERATED_BODY()
public:
    void Decide();

private:
    bool TryDash(const FGHActorAuthority& Source, const AActor& Threat);
    friend class FGHCombatGuardTest;
    virtual void OnPossess(APawn* InPawn) override;
    UPROPERTY(Config) uint8 MeleeEntry = uint8(GH::Pack::EEntry::Sword);
    UPROPERTY(Config) TArray<uint8> WearEntries = {uint8(GH::Pack::EEntry::Armor)};
    UPROPERTY(Config) int32 DashSkill = GH::Skills::DefaultDash;
};
