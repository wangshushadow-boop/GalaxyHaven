#include "Combat/GHBeast.h"
#include "Combat/GHArrowTicks.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include <gametools/combat/strike.hpp>

AGHBeast::AGHBeast()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Body")));
    bReplicates = true;
    SetReplicateMovement(true);
}

void AGHBeast::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHBeast, HitPoints);
    DOREPLIFETIME(AGHBeast, Generation);
}

bool GH::Combat::PrepareSight(UWorld& World)
{
    auto* Game = World.GetGameState<AGHGalaxyGameState>();
    if (!Game || !Game->HasAuthority()) return false;
    auto& Structures = Game->Planet().Structures();
    const int32 Before = Structures.Revision();
    Structures.AdvanceBurns();
    return Structures.Revision() != Before;
}

bool AGHBeast::HasSight(const AGHPlanetCharacter& Character, double Range, GH::Combat::FSightStats* Stats) const
{
    return HasSightFrom(GetActorLocation(), Character, Range, Stats);
}

bool AGHBeast::HasSightFrom(const FVector& Position, const AGHPlanetCharacter& Character, double Range,
    GH::Combat::FSightStats* Stats) const
{
    if (Stats) ++Stats->Candidates;
    if (!Character.IsPlayerControlled() || Character.Health() <= 0 || Character.GetWorld() != GetWorld() ||
        FVector::DistSquared(Character.GetActorLocation(), Position) > FMath::Square(Range)) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(BeastSight), true, &Character);
    Query.AddIgnoredActor(this);
    const FVector Eye = GH::Combat::PlayerEye(Character.GetActorLocation(), Character.GetActorUpVector());
    return GH::Combat::HasSightLine(*GetWorld(), Eye, Position, Query, Stats);
}

bool GH::Combat::HasSightLine(UWorld& World, const FVector& Start, const FVector& End,
    const FCollisionQueryParams& Query, FSightStats* Stats)
{
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    auto* Scene = Game ? Game->Planet().Scene() : nullptr;
    // 视线经过的碰撞尚未安装时，请求整段区块，不能把缺失的墙判为可见。
    if (!Scene || !Scene->EnsureSight(Start, End, 1.)) return false;
    if (Stats) ++Stats->Rays;
    return !World.LineTraceTestByChannel(Start, End, ECC_Visibility, Query);
}

bool AGHBeast::Strike(AGHPlanetCharacter& Pawn, int32 Power, FGHImpactEvent& Event, int32 DrainBp)
{
    using namespace gametools::combat;
    if (!HasAuthority() || Health() <= 0 || Pawn.Health() <= 0 || DrainBp < 0 || DrainBp > full_bp ||
        Event.Encounter != Encounter() || Event.Life != Pawn.Actions().Life()) return false;
    const DamagePart Parts[]{{Power}};
    const auto Hit = resolve_strike({Parts}, {Health()});
    if (Hit.status != HitStatus::Success) return false;
    CommitHit(Pawn, Hit, Event, DrainBp);
    return true;
}

void AGHBeast::CommitHit(AGHPlanetCharacter& Pawn, const gametools::combat::StrikeResult& Hit,
    FGHImpactEvent& Event, int32 DrainBp)
{
    Event.Damage(Hit);
    HitPoints = Hit.after.hp;
    const bool bPoison = Event.Source == EGHImpactSource::Poison;
    if (bPoison)
        ForceNetUpdate();
    else if (Hit.applied || Hit.absorbed)
        RecordHit(Pawn, Hit.applied, Event.Source == EGHImpactSource::Arrow || Event.Source == EGHImpactSource::Firearm);

    // 每个目标只按实扣生命取整。击败回调可能重入或清空攻击者动作，须先完成本击恢复。
    if (DrainBp && Hit.applied > 0 && Event.Source == EGHImpactSource::Melee &&
        Event.bSword && Event.Life == Pawn.Actions().Life())
        Pawn.DrainHealth(Hit.applied, DrainBp);
    if (Hit.downed_now)
    {
        ClearPoison();
        NotifyDefeat(Pawn, bPoison ? Event.ServerMs / 1000. : GetWorld()->GetTimeSeconds());
    }
}

void AGHBeast::RangedHit(AGHPlanetCharacter& Pawn, FVector Point,
    int32 Power, int32 ShotId, EGHImpactSource Source, FVector Direction, bool bHeavy, const FGHArrowEffect& Effect)
{
    if (!HasAuthority() || Power < 0 || (Source != EGHImpactSource::Arrow && Source != EGHImpactSource::Firearm) ||
        !SettlePoison()) return;
    // 以实际弹道计算受力方向。箭离弦后即使射手绕到背面或换枪，也不改变这一击。
    auto Event = FGHImpactEvent::Contact(Pawn, *this, Source, Point, -Direction);
    Event.Instance = ShotId;
    const double Now = GetWorld()->GetTimeSeconds();
    const bool bContinue = RangedEncounter == Encounter() && Now <= RangedChainUntil;
    Event.Tier = bHeavy ? 2 : bContinue ? RangedChain : 0;
    if (!Strike(Pawn, Power, Event)) return;
    if (Event.Applied > 0 && !Event.bDowned)
    {
        RangedEncounter = Encounter();
        RangedChainUntil = Now + 1.25;
        RangedChain = Event.Tier == 2 ? 0 : Event.Tier + 1;
        ApplyRangedReaction(Direction, Event.Tier);
        if (Source == EGHImpactSource::Arrow && Effect.Kind == FGHArrowEffect::EKind::Poison && Effect.Valid())
            ApplyPoison(Pawn, Effect);
    }
    if (IsValid(&Pawn)) Pawn.Actions().PublishImpact(Event);
}

void AGHBeast::ApplyPoison(AGHPlanetCharacter& Shooter, const FGHArrowEffect& Effect)
{
    auto* Poison = Poisons.FindByPredicate([&](const FPoison& P) { return P.Source.Get() == &Shooter; });
    if (!Poison)
    {
        Poison = &Poisons.AddDefaulted_GetRef();
        Poison->Encounter = Encounter();
    }
    Poison->Apply(FGHArrowSource(Shooter), Effect, GH::Archery::TimeMs(*GetWorld()), PoisonSerial);
    GH::Archery::Schedule(*this, PoisonTimer, Poisons, &AGHBeast::AdvancePoison);
}

TOptional<double> AGHBeast::NextPoisonTime() const
{
    int64 NextMs = MAX_int64;
    for (const auto& Poison : Poisons)
        if (Poison.NextMs < Poison.EndMs) NextMs = FMath::Min(NextMs, Poison.NextMs);
    if (NextMs == MAX_int64) return {};
    return NextMs / 1000.;
}

// 新接触和自然回血都要让已到期的毒跳先结算。死亡通知可销毁或重置目标。
bool AGHBeast::SettlePoison(const FGHArrowSource* Ending)
{
    if (!HasAuthority() || !Health()) return false;
    if (Poisons.IsEmpty()) return true;
    const int32 Before = Encounter();
    GH::Archery::Advance(Poisons, GH::Archery::TimeMs(*GetWorld()), Ending, [this](const FPoison& Poison)
    {
        using GH::Archery::ETickResult;
        auto* Shooter = Poison.Source.Get();
        if (!Shooter || Poison.Encounter != Encounter()) return ETickResult::Expired;
        // 共用实伤和击败出口，不发布直击反馈，也不更新仇恨、参战期限或连击。
        FGHImpactEvent Event;
        Event.Source = EGHImpactSource::Poison;
        // 补算使用本跳的原定时刻，不能把贡献判定推迟到唤醒帧。
        Event.ServerMs = Poison.NextMs;
        Event.Life = Shooter->Actions().Life();
        Event.Encounter = Poison.Encounter;
        return Strike(*Shooter, Poison.Stacks * Poison.Rules.Power, Event) && !Event.bDowned ?
            ETickResult::Applied : ETickResult::Expired;
    });
    if (!IsValid(this) || !Health() || Encounter() != Before) return false;
    if (Poisons.IsEmpty()) GetWorldTimerManager().ClearTimer(PoisonTimer);
    return true;
}

void AGHBeast::AdvancePoison()
{
    if (SettlePoison() && !Poisons.IsEmpty())
        GH::Archery::Schedule(*this, PoisonTimer, Poisons, &AGHBeast::AdvancePoison);
}

void AGHBeast::ClearPoison()
{
    if (Poisons.IsEmpty()) return;
    Poisons.Reset();
    GetWorldTimerManager().ClearTimer(PoisonTimer);
}

void AGHBeast::EndPlay(const EEndPlayReason::Type Reason)
{
    ClearPoison();
    Super::EndPlay(Reason);
}
