#include "Planet/GHWildBeast.h"
#include "Combat/GHMeleeContact.h"
#include "AI/GHWildBrain.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/combat/heal.hpp>

AGHWildBeast::FOnAppeared AGHWildBeast::Appeared;

AGHWildBeast::AGHWildBeast()
{
    // 只为活动个体创建 Actor。多个玩家观察同一只兽时共享同一代次和战斗状态。
    bAlwaysRelevant = true;
    SetNetUpdateFrequency(10.f);
    GetReplicatedMovement_Mutable().RotationQuantizationLevel = ERotatorQuantization::ShortComponents;
}

void AGHWildBeast::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHWildBeast, Number, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHWildBeast, DefinitionId, COND_InitialOnly);
    DOREPLIFETIME(AGHWildBeast, CurrentPhase);
    DOREPLIFETIME(AGHWildBeast, StaggerUntil);
    DOREPLIFETIME(AGHWildBeast, Focus);
}

const FGHMonsterDefinition* AGHWildBeast::Definition() const
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Species = State ? State->Catalogs().Monsters().Find(DefinitionId) : nullptr;
    return Species && Species->Site == EGHMonsterSite::Field ? Species : nullptr;
}

void AGHWildBeast::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority() && GetNetMode() == NM_DedicatedServer)
    {
        // 单独放入世界的野兽也使用目录中的第一种，无须在构造函数中维护默认属性。
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Local = State ? &State->Catalogs().Monsters().WildMonsterIds : nullptr;
        if (!DefinitionId && Local && !Local->IsEmpty()) DefinitionId = (*Local)[0];
        const auto* Species = Local && Local->Contains(DefinitionId) ? Definition() : nullptr;
        if (!Species || (Species->Brain != EGHMonsterBrain::Hunter && Species->Brain != EGHMonsterBrain::CautiousHunter))
        {
            Destroy();
            return;
        }
        if (Species->Brain == EGHMonsterBrain::CautiousHunter)
        {
            Brain = NewObject<UGHWildBrain>(this);
            if (!Brain->Initialize())
            {
                Destroy();
                return;
            }
        }
        HitPoints = LifeHealth = Species->Health;
    }
    if (GetNetMode() == NM_Client) Appeared.Broadcast(*this);
}

TOptional<EGHWildChoice> AGHWildBeast::ChooseTactic(const FGHWildChoiceInput& Input)
{
    if (!HasAuthority() || GetNetMode() != NM_DedicatedServer || CurrentPhase != EGHWildPhase::Chase ||
        Health() <= 0 || StaggerUntil || !FMath::IsFinite(Input.Health01) || Input.Health01 < 0.f || Input.Health01 > 1.f)
        return {};

    // 普通猎手只有一种战术，走原有追击判断，不加载也不执行策略树。
    if (!Brain && Input.Brain == EGHMonsterBrain::Hunter && Input.bCanPursue)
        return EGHWildChoice::Pursue;
    if (Brain && Input.Brain == EGHMonsterBrain::CautiousHunter)
        return Brain->Choose(Input);
    return {};
}

double AGHWildBeast::MeleeRadius(const FGHMeleeShape& Shape) const
{
    return Shape.WildRadiusCm;
}

bool AGHWildBeast::CanReach(const AGHPlanetCharacter& Character) const
{
    return Health() > 0 && HasSight(Character, GH::Debug::Read(GetWorld(), EGHParam::WildPlayerRange));
}

// 守卫判断威胁、收招举剑和实际扑咬共用本轮预警锁定的距离及当前视线。
EGHMissReason AGHWildBeast::CheckBite(const AGHPlanetCharacter& Fighter, GH::Combat::FSightStats* Stats) const
{
    if (CurrentPhase != EGHWildPhase::Windup || !FocusedOn(Fighter) || Health() <= 0) return EGHMissReason::Invalid;
    if (FVector::DistSquared(GetActorLocation(), Fighter.GetActorLocation()) > FMath::Square(AttackRange))
        return EGHMissReason::Range;
    return HasSight(Fighter, AttackRange, Stats) ? EGHMissReason::None : EGHMissReason::Blocked;
}

FGHActorIntent AGHWildBeast::TargetIntent() const
{
    FGHActorIntent Intent;
    Intent.Source = Target();
    Intent.Control = FocusEpoch.Control;
    Intent.Life = FocusEpoch.Life;
    return Intent;
}

void AGHWildBeast::SetPhase(EGHWildPhase Next, AGHPlanetCharacter* NewTarget)
{
    const bool bEndWindup = CurrentPhase == EGHWildPhase::Windup && Next != EGHWildPhase::Windup;
    const bool bRelease = Next == EGHWildPhase::Return || Next == EGHWildPhase::Down || Next == EGHWildPhase::Roam;
    if (bRelease)
    {
        StaggerUntil = 0.;
        Push = {};
        NewTarget = nullptr;
    }
    if (bRelease || (NewTarget && !FocusedOn(*NewTarget)))
    {
        Focus = NewTarget;
        FocusEpoch = NewTarget ? FGHActionEpoch(*NewTarget) : FGHActionEpoch{};
        bNewTarget = NewTarget != nullptr;
        ProvokedUntil = 0.;
        LastKnown.Reset();
    }
    CurrentPhase = Next;
    PhaseStart = GetWorld()->GetTimeSeconds();
    if (Next == EGHWildPhase::Down) HealAfter.Reset();
    // 纯近战回巢和死亡重生仍回满。远程受伤后重选站位也保留剩余生命。
    if (Next == EGHWildPhase::Roam && !HealAfter)
    {
        ClearPoison();
        HitPoints = LifeHealth;
    }
    // 只在阶段切换时取新值，预警中途调整不会改变该次攻击的时长、范围或伤害。
    switch (Next)
    {
    case EGHWildPhase::Windup:
        if (!++BiteSerial) ++BiteSerial;
        PhaseDuration = GH::Debug::Read(GetWorld(), EGHParam::WildWindup) / 1000.;
        AttackRange = GH::Debug::Read(GetWorld(), EGHParam::WildBite);
        if (const auto* Species = Definition()) AttackPower = Species->Power;
        break;
    case EGHWildPhase::Recover: PhaseDuration = GH::Debug::Read(GetWorld(), EGHParam::WildRecover) / 1000.; break;
    case EGHWildPhase::Down:
        if (const auto* Species = Definition()) PhaseDuration = Species->RespawnMs / 1000.;
        break;
    default: PhaseDuration = 0.; break;
    }
    if (bEndWindup) WindupEnded.ExecuteIfBound(*this);
    ForceNetUpdate();
}

FGHCounterInput AGHWildBeast::CounterInput() const
{
    return {AttackPower, {}};
}

bool AGHWildBeast::RecoverAtHome(double Now)
{
    // 回巢后只计游荡期间的恢复，不补追击和回程时间。到期毒伤优先于回血。
    if (!HealAfter || Now < *HealAfter) return true;
    if (!SettleEffects()) return false;
    HitPoints = gametools::combat::resolve_heal(Health(), LifeHealth, FMath::Max(1, LifeHealth / 20)).hp_after;
    if (HitPoints == LifeHealth)
    {
        HealAfter.Reset();
        ClearPoison();
    }
    else HealAfter = Now + 1.;
    return true;
}

void AGHWildBeast::NotifyDefeat(const FGHActorAuthority& Killer, double DefeatTime)
{
    SetPhase(EGHWildPhase::Down);
    Defeated.ExecuteIfBound(*this, Killer, DefeatTime);
}

void AGHWildBeast::RecordHit(const FGHActorAuthority& Source, int32 Applied, bool bRanged)
{
    auto* Character = Source.Current();
    if (!Character) return;
    if (HitPoints)
    {
        bReconsiderTactic = true;
        // 预警和收招保留已经锁定的目标。远程开战后，近战补刀也会推迟回血。
        if (CurrentPhase == EGHWildPhase::Roam || CurrentPhase == EGHWildPhase::Return ||
            (bRanged && CurrentPhase == EGHWildPhase::Chase && !FocusedOn(*Character)))
            SetPhase(EGHWildPhase::Chase, Character);
        else ForceNetUpdate();
        if (bRanged || HealAfter)
        {
            const double Now = GetWorld()->GetTimeSeconds();
            if (bRanged && FocusedOn(*Character))
            {
                LastKnown = Character->GetActorLocation();
                ProvokedUntil = Now + GH::Debug::Read(GetWorld(), EGHParam::WildProvokedMs) * .001;
            }
            HealAfter = Now + GH::Debug::Read(GetWorld(), EGHParam::WildHealDelayMs) * .001;
        }
    }
    // 致命直击也先登记贡献。毒伤不经过 RecordHit，不能借每跳伤害刷新贡献。
    if (Applied > 0) DirectHit.ExecuteIfBound(*this, Source);
    UE_LOG(LogTemp, Display, TEXT("Wild hit id=%d generation=%d applied=%d hp=%d down=%d"),
        Number, Generation, Applied, HitPoints, !HitPoints);
}

void AGHWildBeast::TryApplyMeleeReaction(const AGHPlanetCharacter& Attacker, const FGHMeleeControl& Rules)
{
    ApplyControl(GetActorLocation() - Attacker.GetActorLocation(),Rules);
}

void AGHWildBeast::ApplyControl(FVector Direction, const FGHMeleeControl& Rules)
{
    if (!HasAuthority() || !Health() || Rules.StaggerMs <= 0 || Rules.PushStepCm <= 0 ||
        CurrentPhase == EGHWildPhase::Return || CurrentPhase == EGHWildPhase::Down) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < Push.GuardUntil) return;
    const bool bWindup = CurrentPhase == EGHWildPhase::Windup;
    if (bWindup && !Rules.bInterrupt) return;
    if (bWindup) SetPhase(EGHWildPhase::Chase);
    StaggerUntil = Now + Rules.StaggerMs * .001;
    Push.Direction = Direction.GetSafeNormal();
    Push.Encounter = Encounter();
    Push.Started = Now;
    Push.GuardUntil = StaggerUntil + Rules.ControlGuardMs * .001;
    Push.Step = Rules.PushStepCm;
    Push.Distance = Rules.PushCm;
    Push.Moved = 0.;
    ForceNetUpdate();
    UE_LOG(LogTemp, Verbose, TEXT("GHControl begin id=%d generation=%d ms=%d push=%d interrupt=%d"),
        GetNumber(), Encounter(), Rules.StaggerMs, Rules.PushCm, bWindup);
}
