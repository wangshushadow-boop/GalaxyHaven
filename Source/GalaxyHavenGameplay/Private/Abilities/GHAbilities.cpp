#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Debug/GHDebug.h"
#include "Debug/GHDebugVitals.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "NativeGameplayTags.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/RootMotionSource.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include <gametools/skill/eligibility.hpp>

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_GHDashCooldown, "GalaxyHaven.Cooldown.Dash");

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_GHDashCost, "GalaxyHaven.Cost.Dash");

bool GH::Debug::Refill(AGHPlanetCharacter& Character, bool bHealth)
{
    if (!Enabled() || !Character.HasAuthority() || Character.GetNetMode() != NM_DedicatedServer ||
        Character.Health() <= 0) return false;
    const int32 Limit = int32(Read(Character.GetWorld(),bHealth ? P::HealthLimit : P::StaminaLimit));
    if ((bHealth ? Character.Health() : Character.Stamina()) >= Limit) return false;
    Character.GetAbilitySystemComponent()->SetNumericAttributeBase(
        bHealth ? UGHVitals::GetHealthAttribute() : UGHVitals::GetStaminaAttribute(),Limit);
    Character.ForceNetUpdate();
    return true;
}

static int32 DashCostFor(const AGHPlanetCharacter& Character)
{
    const auto& Moves = Character.Actions();
    return GH::Debug::Enabled() && Moves.InfiniteStaminaLife == Moves.Life() ? 0 :
        int32(GH::Debug::Read(Character.GetWorld(),EGHParam::DashCost));
}

void UGHVitals::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION_NOTIFY(UGHVitals, Health, COND_None, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UGHVitals, Stamina, COND_OwnerOnly, REPNOTIFY_Always);
}

void UGHVitals::OnRep_Health(const FGameplayAttributeData& Old)
{
    GAMEPLAYATTRIBUTE_REPNOTIFY(UGHVitals, Health, Old);
}

void UGHVitals::OnRep_Stamina(const FGameplayAttributeData& Old)
{
    GAMEPLAYATTRIBUTE_REPNOTIFY(UGHVitals, Stamina, Old);
}

UGHDashCost::UGHDashCost()
{
    auto& Cost = Modifiers.AddDefaulted_GetRef();
    Cost.Attribute = UGHVitals::GetStaminaAttribute();
    Cost.ModifierOp = EGameplayModOp::AddBase;
    FSetByCallerFloat Amount;
    Amount.DataTag = TAG_GHDashCost;
    Cost.ModifierMagnitude = Amount;
}

UGHDashCooldown::UGHDashCooldown()
{
    DurationPolicy = EGameplayEffectDurationType::HasDuration;
    DurationMagnitude = FScalableFloat(2.f);
    auto* Tags = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("CooldownTags"));
    GEComponents.Add(Tags);
    FInheritedTagContainer Granted;
    Granted.AddTag(TAG_GHDashCooldown);
    Tags->SetAndApplyTargetTagChanges(Granted);
}

UGHDashAbility::UGHDashAbility()
{
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    // 只有游戏的权威请求入口能够激活，客户端不能绕开回执与资格复核。
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ServerOnly;
    CostGameplayEffectClass = UGHDashCost::StaticClass();
    CooldownGameplayEffectClass = UGHDashCooldown::StaticClass();
}

bool UGHDashAbility::CheckCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayTagContainer* Tags) const
{
    const auto* Character = Info ? Cast<AGHPlanetCharacter>(Info->AvatarActor.Get()) : nullptr;
    return Character && Character->Stamina() >= DashCostFor(*Character);
}

void UGHDashAbility::ApplyCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayAbilityActivationInfo Activation) const
{
    const float Cost = float(DashCostFor(*CastChecked<AGHPlanetCharacter>(Info->AvatarActor.Get())));
    auto Effect = MakeOutgoingGameplayEffectSpec(Handle,Info,Activation,CostGameplayEffectClass);
    Effect.Data->SetSetByCallerMagnitude(TAG_GHDashCost,-Cost);
    ApplyGameplayEffectSpecToOwner(Handle,Info,Activation,Effect);
}

void UGHDashAbility::ApplyCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayAbilityActivationInfo Activation) const
{
    const float Duration = float(GH::Debug::Read(Info->AvatarActor->GetWorld(),EGHParam::DashCooldownMs) / 1000.);
    auto Effect = MakeOutgoingGameplayEffectSpec(Handle,Info,Activation,CooldownGameplayEffectClass);
    Effect.Data->SetDuration(Duration,true);
    ApplyGameplayEffectSpecToOwner(Handle,Info,Activation,Effect);
}

void UGHDashAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    const FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Trigger)
{
    auto* Character = Cast<AGHPlanetCharacter>(Info->AvatarActor.Get());
    const bool bCommitted = Character && CommitAbility(Handle, Info, Activation);
    if (bCommitted)
    {
        auto* Move = Character->GetCharacterMovement();
        const FVector Forward = FVector::VectorPlaneProject(Character->GetActorForwardVector(),
            Move->GetGravityDirection()).GetSafeNormal();
        // 使用角色移动组件的根运动与碰撞校正，不能穿墙或沿世界 Z 轴冲离球面。
        auto Dash = MakeShared<FRootMotionSource_ConstantForce>();
        Dash->InstanceName = TEXT("GHDash");
        Dash->Priority = 500;
        Dash->Duration = float(GH::Debug::Read(Character->GetWorld(),EGHParam::DashDurationMs) / 1000.);
        Dash->Force = Forward * GH::Debug::Read(Character->GetWorld(),EGHParam::DashSpeed);
        Dash->AccumulateMode = ERootMotionAccumulateMode::Override;
        Dash->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::SetVelocity;
        Move->ApplyRootMotionSource(Dash);
    }
    EndAbility(Handle, Info, Activation, false, !bCommitted);
}

UAbilitySystemComponent* AGHPlanetCharacter::GetAbilitySystemComponent() const
{
    return Abilities;
}

void AGHPlanetCharacter::PossessedBy(AController* NewController)
{
    Super::PossessedBy(NewController);
    Abilities->InitAbilityActorInfo(this, this);
    // 旅程进度归控制器。替换角色时只恢复已学技能，不重复扣费。
    const auto* Journey = NewController->FindComponentByClass<UGHJourney>();
    if (Journey && Journey->State().bLearned && !KnowsDash()) LearnDash();
}

void AGHPlanetCharacter::OnRep_Controller()
{
    Super::OnRep_Controller();
    Abilities->InitAbilityActorInfo(this, this);
}

int32 AGHPlanetCharacter::Health() const
{
    return FMath::RoundToInt(Vitals->Health.GetCurrentValue());
}

int32 AGHPlanetCharacter::Stamina() const
{
    return FMath::RoundToInt(Vitals->Stamina.GetCurrentValue());
}

bool AGHPlanetCharacter::KnowsDash() const
{
    return Abilities->FindAbilitySpecFromClass(UGHDashAbility::StaticClass()) != nullptr;
}

bool AGHPlanetCharacter::LearnDash()
{
    if (!HasAuthority() || KnowsDash() || !IsPlayerControlled() || Health() <= 0) return false;
    return Abilities->GiveAbility(FGameplayAbilitySpec(UGHDashAbility::StaticClass())).IsValid();
}

int64 AGHPlanetCharacter::DashCooldownMs() const
{
    // HUD 每帧查询，只读现有冷却效果，避免构造包含施法者的临时数组。
    for (const FActiveGameplayEffect& Effect : &Abilities->GetActiveGameplayEffects())
    {
        if (Effect.Spec.Def != GetDefault<UGHDashCooldown>()) continue;
        const double Remaining = Effect.GetTimeRemaining(GetWorld()->GetTimeSeconds());
        return Remaining > 0. ? FMath::CeilToInt64(Remaining * 1000.) : 0;
    }
    return 0;
}

bool AGHPlanetCharacter::TryDash()
{
    if (!HasAuthority() || !IsPlayerControlled()) return false;
    const bool bBlocked = !Actions().Allows(EGHMotion::Dash) ||
        !GetCharacterMovement()->IsMovingOnGround() || bIsCrouched;
    using namespace gametools::skill;
    const int32 Cost = DashCostFor(*this);
    const auto Eligibility = check_cast(KnowsDash(), bBlocked, Stamina(), Cost, DashCooldownMs());
    if (Eligibility.status != CastStatus::Success ||
        !Abilities->TryActivateAbilityByClass(UGHDashAbility::StaticClass(), false)) return false;

    // 成本和冷却已由 GAS 在 CommitAbility 中一起提交，恢复从最后一次疾步开始计时。
    Actions().Commit(EGHMotion::Dash);
    StartStaminaRecovery();
    ForceNetUpdate();
    return true;
}

void AGHPlanetCharacter::StartStaminaRecovery()
{
    const float Period = float(GH::Debug::Read(GetWorld(),EGHParam::RecoveryStepMs) / 1000.);
    const float Delay = float(GH::Debug::Read(GetWorld(),EGHParam::RecoveryStartMs) / 1000.);
    GetWorldTimerManager().SetTimer(RecoveryTimer, this, &AGHPlanetCharacter::RecoverStamina, Period, true, Delay);
}

void AGHPlanetCharacter::RecoverStamina()
{
    const int32 Cap = int32(GH::Debug::Read(GetWorld(),EGHParam::StaminaLimit));
    const int32 Gain = int32(GH::Debug::Read(GetWorld(),EGHParam::RecoveryPoints));
    Abilities->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), FMath::Min(Cap, Stamina() + Gain));
    if (Stamina() >= Cap) GetWorldTimerManager().ClearTimer(RecoveryTimer);
}
