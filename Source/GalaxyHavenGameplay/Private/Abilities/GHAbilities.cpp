#include "Abilities/GHAbilities.h"
#include "Abilities/GHSkillCatalog.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHTrainingRules.h"
#include "Debug/GHDebug.h"
#include "Debug/GHDebugVitals.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "NativeGameplayTags.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/RootMotionSource.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include <gametools/attributes/value.hpp>
#include <gametools/skill/eligibility.hpp>
#include <gametools/skill/grants.hpp>
#include <algorithm>

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_GHDashCooldown, "GalaxyHaven.Cooldown.Dash");

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_GHDashCost, "GalaxyHaven.Cost.Dash");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_GHRiposte, "GalaxyHaven.Combat.Riposte");

UGHRiposte::UGHRiposte()
{
    DurationPolicy = EGameplayEffectDurationType::HasDuration;
    FSetByCallerFloat Duration;
    Duration.DataTag = TAG_GHRiposte;
    DurationMagnitude = Duration;
    // 引擎的 SetStackingType 仅在编辑器中可用。专服和客户端也要构造相同的效果。
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    StackingType = EGameplayEffectStackingType::AggregateByTarget;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    StackLimitCount = 1;
    StackDurationRefreshPolicy = EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication;
    auto* Tags = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("RiposteTags"));
    GEComponents.Add(Tags);
    FInheritedTagContainer Granted;
    Granted.AddTag(TAG_GHRiposte);
    Tags->SetAndApplyTargetTagChanges(Granted);
}

static const FActiveGameplayEffect* FindRiposte(const UAbilitySystemComponent& System)
{
    for (const auto& Effect : &System.GetActiveGameplayEffects())
        if (Effect.Spec.Def == GetDefault<UGHRiposte>() && !Effect.IsPendingRemove) return &Effect;
    return nullptr;
}

static const FActiveGameplayEffect* ActiveRiposte(const UAbilitySystemComponent& System)
{
    if (!System.HasMatchingGameplayTag(TAG_GHRiposte)) return nullptr;
    const auto* Effect = FindRiposte(System);
    // 本帧 GAS 可能还没清除标签。提示和起招都以效果的截止时刻为准。
    return Effect && !Effect->bIsInhibited && Effect->GetTimeRemaining(System.GetWorld()->GetTimeSeconds()) > 0.f
        ? Effect : nullptr;
}

bool AGHPlanetCharacter::RiposteReady() const
{
    return ActiveRiposte(*Abilities) != nullptr;
}

void GH::Combat::GrantRiposte(AGHPlanetCharacter& Character, const FGHGuardRules& Guard)
{
    if (!Character.HasAuthority() || !Guard.Valid() || !Guard.RiposteBp) return;
    auto& System = *Character.GetAbilitySystemComponent();
    // 反击不按等级缩放，Level 可精确保存并复制本次加成基点。刷新时连同时长一起替换。
    FGameplayEffectSpec Spec(GetDefault<UGHRiposte>(), System.MakeEffectContext(), float(Guard.RiposteBp));
    Spec.SetSetByCallerMagnitude(TAG_GHRiposte, Guard.RiposteMs / 1000.f);
    System.ApplyGameplayEffectSpecToSelf(Spec);
}

void GH::Combat::ClearRiposte(AGHPlanetCharacter& Character)
{
    if (!Character.HasAuthority()) return;
    auto& System = *Character.GetAbilitySystemComponent();
    if (const auto* Effect = FindRiposte(System)) System.RemoveActiveGameplayEffect(Effect->Handle);
}

int32 GH::Combat::ConsumeRiposte(AGHPlanetCharacter& Character, int32 BasePower)
{
    if (!Character.HasAuthority() || BasePower <= 0) return BasePower;
    auto& System = *Character.GetAbilitySystemComponent();
    const auto* Effect = ActiveRiposte(System);
    if (!Effect) return BasePower;
    using namespace gametools::attributes;
    const Modifier Bonus[]{{ModifierKind::RateBp, int32(Effect->Spec.GetLevel())}};
    const auto Power = evaluate(BasePower, Bonus, 0, MAX_int32);
    return Power.status == ValueStatus::Success && System.RemoveActiveGameplayEffect(Effect->Handle)
        ? Power.value : BasePower;
}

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

// 学习和换角只认目录编号。具体能力类型只在技能模块中选择。
static TSubclassOf<UGameplayAbility> SkillClass(EGHSkillBehavior Behavior)
{
    switch (Behavior)
    {
    case EGHSkillBehavior::Dash: return UGHDashAbility::StaticClass();
#if WITH_DEV_AUTOMATION_TESTS
    case EGHSkillBehavior::Passive: return UGHPassiveAbility::StaticClass();
#endif
    default: return nullptr;
    }
}

static bool IsLearnedSkill(const FGameplayAbilitySpec& Spec)
{
    return !Spec.PendingRemove && Spec.Ability && Spec.Ability->IsA<UGHLearnedAbility>();
}

// 同类技能各占一个 GAS 输入槽，激活时另核对能力类型。
static FGameplayAbilitySpecHandle FindSkill(const UAbilitySystemComponent& System, int32 SkillId,
    const UGameplayAbility* Expected = nullptr)
{
    for (const auto& Spec : System.GetActivatableAbilities())
        if (Spec.InputID == SkillId && IsLearnedSkill(Spec) && (!Expected || Spec.Ability == Expected))
            return Spec.Handle;
    return {};
}

// 仅在同步激活期间有效。资格复核、效果、根运动和权威动作都读本次快照。
struct FGHDashCast
{
    FGameplayAbilitySpecHandle Handle;
    FGHSkillDefinition Skill;
    uint32 Control;
    int32 Life;
    bool bCommitted = false;

    bool Current(const AGHPlanetCharacter& Pawn) const
    {
        return IsValid(&Pawn) && Pawn.IsCombatant() && Pawn.MatchesControl(Control) &&
            Life == Pawn.Actions().Life() && Pawn.Health() > 0;
    }
};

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
    FSetByCallerFloat Duration;
    Duration.DataTag = TAG_GHDashCooldown;
    DurationMagnitude = Duration;
    auto* Tags = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("CooldownTags"));
    GEComponents.Add(Tags);
    FInheritedTagContainer Granted;
    Granted.AddTag(TAG_GHDashCooldown);
    Tags->SetAndApplyTargetTagChanges(Granted);
}

UGHLearnedAbility::UGHLearnedAbility()
{
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    // 只有游戏的权威请求入口能够激活，客户端不能绕开回执与资格复核。
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ServerOnly;
}

UGHDashAbility::UGHDashAbility()
{
    CostGameplayEffectClass = UGHDashCost::StaticClass();
    CooldownGameplayEffectClass = UGHDashCooldown::StaticClass();
}

bool UGHDashAbility::CheckCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayTagContainer* Tags) const
{
    const auto* Character = Info ? Cast<AGHPlanetCharacter>(Info->AvatarActor.Get()) : nullptr;
    const auto* Pending = Character ? Character->PendingDash : nullptr;
    // 通用标签表示存在疾步冷却，不能据此锁住另一个技能。
    return Pending && Pending->Handle == Handle && !Character->DashCooldownMs(Pending->Skill.Id);
}

bool UGHDashAbility::CheckCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayTagContainer* Tags) const
{
    const auto* Character = Info ? Cast<AGHPlanetCharacter>(Info->AvatarActor.Get()) : nullptr;
    const auto* Pending = Character ? Character->PendingDash : nullptr;
    return Pending && Pending->Handle == Handle && Character->Stamina() >= Pending->Skill.Cost;
}

void UGHDashAbility::ApplyCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayAbilityActivationInfo Activation) const
{
    const auto& Skill = CastChecked<AGHPlanetCharacter>(Info->AvatarActor.Get())->PendingDash->Skill;
    auto Effect = MakeOutgoingGameplayEffectSpec(Handle,Info,Activation,CostGameplayEffectClass);
    Effect.Data->SetSetByCallerMagnitude(TAG_GHDashCost,-float(Skill.Cost));
    ApplyGameplayEffectSpecToOwner(Handle,Info,Activation,Effect);
}

void UGHDashAbility::ApplyCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    FGameplayAbilityActivationInfo Activation) const
{
    const auto& Skill = CastChecked<AGHPlanetCharacter>(Info->AvatarActor.Get())->PendingDash->Skill;
    // SetByCaller 数值不会复制。此效果不按等级缩放，使用可复制的 Level 保存目录已校验的整数编号。
    auto Effect = MakeOutgoingGameplayEffectSpec(Handle,Info,Activation,CooldownGameplayEffectClass,float(Skill.Id));
    Effect.Data->SetSetByCallerMagnitude(TAG_GHDashCooldown,Skill.CooldownMs / 1000.f);
    ApplyGameplayEffectSpecToOwner(Handle,Info,Activation,Effect);
}

void UGHDashAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
    const FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Trigger)
{
    auto* Character = Cast<AGHPlanetCharacter>(Info->AvatarActor.Get());
    auto* Pending = Character ? Character->PendingDash : nullptr;
    // GAS 的消耗与冷却回调可能同步换控，旧技能不能把新角色推走。
    const bool bCommitted = Pending && !Pending->bCommitted && Pending->Handle == Handle &&
        Pending->Current(*Character) && CommitAbility(Handle, Info, Activation) && Pending->Current(*Character);
    if (bCommitted)
    {
        Pending->bCommitted = true;
        auto* Move = Character->GetCharacterMovement();
        const FVector Forward = FVector::VectorPlaneProject(Character->GetActorForwardVector(),
            Move->GetGravityDirection()).GetSafeNormal();
        // 使用角色移动组件的根运动与碰撞校正，不能穿墙或沿世界 Z 轴冲离球面。
        auto Dash = MakeShared<FRootMotionSource_ConstantForce>();
        Dash->InstanceName = GH::Skills::DashRootMotion;
        Dash->Priority = 500;
        Dash->Duration = Pending->Skill.DurationMs / 1000.f;
        Dash->Force = Forward * Pending->Skill.Speed;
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

int32 AGHPlanetCharacter::Health() const
{
    return FMath::RoundToInt(Vitals->Health.GetCurrentValue());
}

int32 AGHPlanetCharacter::Stamina() const
{
    return FMath::RoundToInt(Vitals->Stamina.GetCurrentValue());
}

bool AGHPlanetCharacter::HasSkill(int32 SkillId) const
{
    return SkillId > 0 && FindSkill(*Abilities, SkillId).IsValid();
}

bool AGHPlanetCharacter::IsCombatAI() const
{
    if (!AIDashSkill) return false;
    const auto* AI = SkillOwner.Get();
    return AI && GetController() == AI && AI->GetPawn() == this;
}

bool AGHPlanetCharacter::AuthorizeCombatAI(const AController& AI, int32 DashSkill)
{
    if (!HasAuthority() || GetNetMode() != NM_DedicatedServer ||
        !IsValid(&AI) || AI.IsPlayerController() || AI.GetPawn() != this || GetController() != &AI ||
        SkillOwner.Get() != &AI || AI.FindComponentByClass<UGHPlayerSession>()) return false;
    if (AIDashSkill) return AIDashSkill == DashSkill && KnowsDash(DashSkill);
    const auto* Skill = GH::Skills::Resolve(GetWorld(), DashSkill);
    if (!Skill || !Skill->Supports(EGHAction::Dash)) return false;
    AIDashSkill = DashSkill;
    if (SyncSkills(MakeArrayView(&DashSkill, 1))) return true;
    AIDashSkill = 0;
    return false;
}

bool AGHPlanetCharacter::CanUseSkill(int32 SkillId) const
{
    return HasAuthority() && (IsPlayerControlled() || (SkillId == AIDashSkill && IsCombatAI()));
}

bool AGHPlanetCharacter::GrantSkill(int32 SkillId)
{
    return Health() > 0 && !HasSkill(SkillId) && InstallSkill(SkillId);
}

// 已学技能随控制权恢复，倒地只限制新学习和施放。
bool AGHPlanetCharacter::InstallSkill(int32 SkillId)
{
    if (!CanUseSkill(SkillId)) return false;
    const auto* Definition = GH::Skills::Resolve(GetWorld(), SkillId);
    if (!Definition) return false;
    const auto Ability = SkillClass(Definition->Behavior);
    return Ability && Abilities->GiveAbility(FGameplayAbilitySpec(Ability, 1, SkillId)).IsValid();
}

static void RevokeSkills(UAbilitySystemComponent& System, TFunctionRef<bool(int32)> Revoke)
{
    // 先记下句柄，避免在遍历 GAS 容器时修改它们。
    TArray<FGameplayAbilitySpecHandle> Skills;
    TArray<FActiveGameplayEffectHandle> Cooldowns;
    for (const auto& Spec : System.GetActivatableAbilities())
        if (IsLearnedSkill(Spec) && Revoke(Spec.InputID)) Skills.Add(Spec.Handle);
    for (const auto& Effect : &System.GetActiveGameplayEffects())
        if (!Effect.IsPendingRemove && Effect.Spec.Def == GetDefault<UGHDashCooldown>() &&
            Revoke(int32(Effect.Spec.GetLevel()))) Cooldowns.Add(Effect.Handle);
    for (const auto& Handle : Skills) System.ClearAbility(Handle);
    for (const auto& Handle : Cooldowns) System.RemoveActiveGameplayEffect(Handle);
}

bool AGHPlanetCharacter::RestoreSkills(TConstArrayView<int32> Learned)
{
    AIDashSkill = 0;
    // 换人时，即使两本技能簿有相同的编号，也不能继承上一个人的句柄或冷却。
    if (SkillOwner.Get() != GetController()) RevokeSkills(*Abilities, [](int32) { return true; });
    SkillOwner = GetController();
    // AI 每次接管都要由专服重新授权。原控制器暂时离开时，保留原有 GAS 冷却至授权对账。
    return !IsPlayerControlled() || SyncSkills(Learned);
}

bool AGHPlanetCharacter::SyncSkills(TConstArrayView<int32> Learned)
{
    const auto All = [](int32) { return true; };
    TArray<int32> Held;
    for (const auto& Spec : Abilities->GetActivatableAbilities())
        if (IsLearnedSkill(Spec)) Held.Add(Spec.InputID);
    // 保留已购记录。只把当前在售目录中可用的技能交给 GAS，停用后重上架无需再次购买。
    TArray<int32> Active;
    for (int32 Id : Learned)
    {
        if (Id <= 0 || Id > GH::Skills::MaxId)
        {
            RevokeSkills(*Abilities, All);
            return false;
        }
        if (GH::Skills::Resolve(GetWorld(), Id)) Active.Add(Id);
    }
    const auto Plan = gametools::skill::plan_grants({Held.GetData(), size_t(Held.Num())},
        {Active.GetData(), size_t(Active.Num())});
    if (Plan)
    {
        if (!Plan->revoke.empty())
            RevokeSkills(*Abilities, [&Plan](int32 Id)
            {
                return std::binary_search(Plan->revoke.begin(), Plan->revoke.end(), Id);
            });
        for (const int32 Id : Plan->grant)
        {
            if (InstallSkill(Id)) continue;
            RevokeSkills(*Abilities, All);
            return false;
        }
        return true;
    }
    RevokeSkills(*Abilities, All);
    return false;
}

bool AGHPlanetCharacter::KnowsDash(int32 SkillId) const
{
    return FindSkill(*Abilities, SkillId, GetDefault<UGHDashAbility>()).IsValid();
}

int64 AGHPlanetCharacter::DashCooldownMs(int32 SkillId) const
{
    // HUD 每帧查询，只读现有冷却效果，避免构造包含施法者的临时数组。
    for (const FActiveGameplayEffect& Effect : &Abilities->GetActiveGameplayEffects())
    {
        if (Effect.Spec.Def != GetDefault<UGHDashCooldown>() || int32(Effect.Spec.GetLevel()) != SkillId) continue;
        const double Remaining = Effect.GetTimeRemaining(GetWorld()->GetTimeSeconds());
        if (Remaining > 0.) return FMath::CeilToInt64(Remaining * 1000.);
    }
    return 0;
}

bool AGHPlanetCharacter::TryDash(int32 SkillId, bool* bInsufficientStamina)
{
    if (bInsufficientStamina) *bInsufficientStamina = false;
    if (Health() <= 0 || !CanUseSkill(SkillId) || PendingDash) return false;
    const auto* Definition = GH::Skills::Resolve(GetWorld(),SkillId);
    if (!Definition || !Definition->Supports(EGHAction::Dash)) return false;
    FGHDashCast Attempt{FindSkill(*Abilities, SkillId, GetDefault<UGHDashAbility>()), *Definition,
        ControlId(), Actions().Life()};
    if (const auto* Session = IsPlayerControlled() ? GetController()->FindComponentByClass<UGHPlayerSession>() : nullptr)
    {
        const auto& Log = Session->State().Quest;
        Attempt.Skill.Cost = Definition->StaminaCost(Log);
        Attempt.Skill.CooldownMs = Definition->Cooldown(Log);
    }
    if (GH::Debug::Enabled() && Actions().InfiniteStaminaLife == Actions().Life()) Attempt.Skill.Cost = 0;
    const bool bBlocked = !Actions().Allows(EGHMotion::Dash) ||
        !GetCharacterMovement()->IsMovingOnGround() || bIsCrouched;
    using namespace gametools::skill;
    const auto Eligibility = check_cast(Attempt.Handle.IsValid(), bBlocked, Stamina(), Attempt.Skill.Cost,
        DashCooldownMs(SkillId));
    if (bInsufficientStamina) *bInsufficientStamina = Eligibility.status == CastStatus::InsufficientResource;
    if (Eligibility.status != CastStatus::Success) return false;

    TGuardValue<FGHDashCast*> Guard(PendingDash,&Attempt);
    if (!Abilities->TryActivateAbility(Attempt.Handle, false) || !Attempt.bCommitted || !Attempt.Current(*this)) return false;

    // 成本和冷却已由 GAS 在 CommitAbility 中一起提交，恢复从最后一次疾步开始计时。
    Actions().Commit(EGHMotion::Dash,&Attempt.Skill);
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
