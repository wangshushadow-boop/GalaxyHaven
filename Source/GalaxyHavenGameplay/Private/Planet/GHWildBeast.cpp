#include "Planet/GHWildBeast.h"
#include "Debug/GHDebug.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/combat/strike.hpp>

AGHWildBeast::FOnAppeared AGHWildBeast::Appeared;

AGHWildBeast::AGHWildBeast()
{
    // H1 只有 10～20 只，允许从星球远景看到背面转过来的野怪。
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
    DOREPLIFETIME(AGHWildBeast, LifeHealth);
}

const FGHMonsterDefinition* AGHWildBeast::Definition() const
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Species = State ? State->GetQuestCatalog().FindMonster(DefinitionId) : nullptr;
    return Species && Species->bWild ? Species : nullptr;
}

void AGHWildBeast::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority())
    {
        // 单独放入世界的野兽也使用目录中的第一种，无须在构造函数中维护默认属性。
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!DefinitionId && State && !State->GetQuestCatalog().WildMonsterIds.IsEmpty())
            DefinitionId = State->GetQuestCatalog().WildMonsterIds[0];
        const auto* Species = Definition();
        if (!Species)
        {
            Destroy();
            return;
        }
        HitPoints = LifeHealth = Species->Health;
    }
    if (GetNetMode() == NM_Client) Appeared.Broadcast(*this);
}

bool AGHWildBeast::CanReach(const AGHPlanetCharacter& Character) const
{
    return Health() > 0 && HasSight(Character, GH::Debug::Read(GetWorld(), EGHParam::WildPlayerRange));
}

AGHWildBeast* AGHWildBeast::Nearest(const AGHPlanetCharacter& Character)
{
    AGHWildBeast* Best = nullptr;
    double Distance = FMath::Square(GH::Debug::Read(Character.GetWorld(), EGHParam::WildPlayerRange));
    for (auto* Beast : TActorRange<AGHWildBeast>(Character.GetWorld()))
    {
        const double D = FVector::DistSquared(Character.GetActorLocation(), Beast->GetActorLocation());
        if (D > Distance || !Beast->CanReach(Character)) continue;
        Best = Beast;
        Distance = D;
    }
    return Best;
}

void AGHWildBeast::SetPhase(EGHWildPhase Next, AGHPlanetCharacter* Player)
{
    if (Next == EGHWildPhase::Return || Next == EGHWildPhase::Down || Next == EGHWildPhase::Roam)
    {
        StaggerUntil = 0.;
        Push = {};
    }
    CurrentPhase = Next;
    PhaseStart = GetWorld()->GetTimeSeconds();
    if (Next == EGHWildPhase::Down) HealAfter.Reset();
    // 纯近战回巢和死亡重生仍回满。远程受伤后重选站位也保留剩余生命。
    if (Next == EGHWildPhase::Roam && !HealAfter) HitPoints = LifeHealth;
    if (!Player) ProvokedUntil = 0.;
    // 只在阶段切换时取新值，预警中途调整不会改变该次攻击的时长、范围或伤害。
    switch (Next)
    {
    case EGHWildPhase::Windup:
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
    Focus = Player;
    FocusLife = Player ? Player->Actions().Life() : 0;
    ForceNetUpdate();
}

void AGHWildBeast::HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
{
    CommitHit(Character, Hit.after.hp, false);
}

void AGHWildBeast::HitByArrow(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
{
    CommitHit(Character, Hit.after.hp, true);
}

void AGHWildBeast::CommitHit(AGHPlanetCharacter& Character, int32 Remaining, bool bRanged)
{
    const int32 Applied = HitPoints - Remaining;
    if (!HasAuthority() || Remaining < 0 || Applied <= 0) return;
    HitPoints = Remaining;
    if (!HitPoints)
    {
        SetPhase(EGHWildPhase::Down);
        // 只有从正生命降到零的那次服务端命中产生一次击败事件。
        Defeated.ExecuteIfBound(*this, Character);
    }
    else
    {
        // 预警和收招保留已经锁定的目标。远程开战后，近战补刀也会推迟回血。
        if (CurrentPhase == EGHWildPhase::Roam || CurrentPhase == EGHWildPhase::Return ||
            (bRanged && CurrentPhase == EGHWildPhase::Chase && Target() != &Character))
            SetPhase(EGHWildPhase::Chase, &Character);
        else ForceNetUpdate();
        if (bRanged || HealAfter)
        {
            const double Now = GetWorld()->GetTimeSeconds();
            if (bRanged && Target() == &Character)
            {
                LastKnown = Character.GetActorLocation();
                ProvokedUntil = Now + GH::Debug::Read(GetWorld(), EGHParam::WildProvokedMs) * .001;
            }
            HealAfter = Now + GH::Debug::Read(GetWorld(), EGHParam::WildHealDelayMs) * .001;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("Wild hit id=%d generation=%d applied=%d hp=%d down=%d"),
        Number, Generation, Applied, HitPoints, !HitPoints);
}

void AGHWildBeast::TryApplyMeleeReaction(const AGHPlanetCharacter& Attacker, const FGHMeleeControl& Rules)
{
    ApplyControl(GetActorLocation() - Attacker.GetActorLocation(),Rules);
}

void AGHWildBeast::ApplyRangedReaction(FVector Direction, uint8 Tier)
{
    // 普通命中短暂停步，连续第三击、满弓和长管手枪可打断扑咬。与近战共用防连控和碰撞检测。
    static constexpr FGHMeleeControl Hits[] = {
        {140,  0, 260, 12, false},
        {210, 14, 260, 12, false},
        {360, 72, 650, 12, true}
    };
    ApplyControl(Direction,Hits[Tier]);
}

void AGHWildBeast::ApplyControl(FVector Direction, const FGHMeleeControl& Rules)
{
    if (!HasAuthority() || !Health() || Rules.StaggerMs <= 0 || Rules.PushStepCm <= 0 ||
        CurrentPhase == EGHWildPhase::Return || CurrentPhase == EGHWildPhase::Down) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < Push.GuardUntil) return;
    const bool bWindup = CurrentPhase == EGHWildPhase::Windup;
    if (bWindup && !Rules.bInterrupt) return;
    if (bWindup) SetPhase(EGHWildPhase::Chase, Target());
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
