#pragma once

#include "AttributeSet.h"
#include "Abilities/GameplayAbility.h"
#include "GameplayEffect.h"
#include "Settings/GHRuleDefaults.h"
#include "GHAbilities.generated.h"

class AGHPlanetCharacter;
struct FGHGuardRules;

namespace GH::Combat
{
    void GrantRiposte(AGHPlanetCharacter& Character, const FGHGuardRules& Guard);
    void ClearRiposte(AGHPlanetCharacter& Character);
    int32 ConsumeRiposte(AGHPlanetCharacter& Character, int32 BasePower);
}

namespace GH::Skills
{
    inline const FName DashRootMotion(TEXT("GHDash"));
}

// 当前生命和体力只通过能力组件修改。初始化、扣费和复制共用该属性集。
UCLASS()
class UGHVitals final : public UAttributeSet
{
    GENERATED_BODY()

public:
    UPROPERTY(ReplicatedUsing=OnRep_Health)
    FGameplayAttributeData Health{float(GH::Defaults::HealthLimit)};
    UPROPERTY(ReplicatedUsing=OnRep_Stamina)
    FGameplayAttributeData Stamina{float(GH::Defaults::StaminaLimit)};

    GAMEPLAYATTRIBUTE_PROPERTY_GETTER(UGHVitals, Health)
    GAMEPLAYATTRIBUTE_PROPERTY_GETTER(UGHVitals, Stamina)

    UFUNCTION()
    void OnRep_Health(const FGameplayAttributeData& Old);
    UFUNCTION()
    void OnRep_Stamina(const FGameplayAttributeData& Old);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
};

UCLASS()
class UGHRiposte final : public UGameplayEffect
{
    GENERATED_BODY()
public:
    UGHRiposte();
};

UCLASS()
class UGHDashCost final : public UGameplayEffect
{
    GENERATED_BODY()
public:
    UGHDashCost();
};

UCLASS()
class UGHDashCooldown final : public UGameplayEffect
{
    GENERATED_BODY()
public:
    UGHDashCooldown();
};

// 只有技能簿授予的能力参与换控交接，角色自身的其他能力不受影响。
UCLASS(Abstract)
class UGHLearnedAbility : public UGameplayAbility
{
    GENERATED_BODY()
public:
    UGHLearnedAbility();
};

// 被动能力的持有状态由 GAS 管理，无主动施放入口。
UCLASS()
class UGHPassiveAbility final : public UGHLearnedAbility
{
    GENERATED_BODY()
public:
    virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
        const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr,
        FGameplayTagContainer* RelevantTags = nullptr) const override { return false; }
};

UCLASS()
class UGHDashAbility final : public UGHLearnedAbility
{
    GENERATED_BODY()
public:
    UGHDashAbility();
    virtual bool CheckCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
        FGameplayTagContainer* Tags = nullptr) const override;
    virtual bool CheckCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
        FGameplayTagContainer* Tags = nullptr) const override;
    virtual void ApplyCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
        FGameplayAbilityActivationInfo Activation) const override;
    virtual void ApplyCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
        FGameplayAbilityActivationInfo Activation) const override;
    virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
        const FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Trigger) override;
};
