#pragma once

#include "AIController.h"
#include "Abilities/GHSkillCatalog.h"
#include "GHGuardController.generated.h"

struct FGHActorAuthority;

// 供专服试验场显式使用，普通 NPC 与代工角色不会自动获得战斗授权。
UCLASS(Config=Game)
class AGHGuardController final : public AAIController
{
    GENERATED_BODY()
public:
    void Decide();
    bool TryDash(const FGHActorAuthority& Source);

private:
    virtual void OnPossess(APawn* InPawn) override;
    UPROPERTY(Config) int32 DashSkill = GH::Skills::DefaultDash;
};
