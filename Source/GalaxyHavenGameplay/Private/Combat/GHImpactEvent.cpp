#include "Combat/GHImpactEvent.h"
#include "Action/GHActions.h"
#include "Combat/GHCombatTarget.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/combat/strike.hpp>

UGHActions::FOnImpact UGHActions::Impact;

FGHImpactEvent FGHImpactEvent::Contact(AGHPlanetCharacter& Pawn, const AActor& Other,
    EGHImpactSource Kind, FVector Position, FVector Direction)
{
    FGHImpactEvent Event{FGHActionEpoch(Pawn)};
    Event.Source = Kind;
    Event.Other = const_cast<AActor*>(&Other);
    Event.Encounter = GH::Combat::Generation(&Other);
    if (Kind == EGHImpactSource::Melee || Kind == EGHImpactSource::Practice)
    {
        const auto& Frame = Pawn.Actions().AuthorityFrame();
        Event.Instance = Frame.Instance;
        Event.OriginPress = Frame.OriginPress;
        Event.Tier = Frame.Tier;
        Event.Combo = Frame.Combo;
        Event.bSword = Frame.bSword;
    }
    Event.Point = Position;
    const auto& Transform = Kind == EGHImpactSource::Counter ? Pawn.GetActorTransform() : Other.GetActorTransform();
    Event.LocalPoint = Transform.InverseTransformPosition(Position);
    Event.Normal = Direction.GetSafeNormal(UE_SMALL_NUMBER, Pawn.GetActorForwardVector());
    return Event;
}

void FGHImpactEvent::Damage(const gametools::combat::StrikeResult& Result)
{
    Applied = Result.applied;
    Absorbed = Result.absorbed;
    bDowned = Result.downed_now;
}

void UGHActions::PublishImpact(FGHImpactEvent Event)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->HasAuthority() || Event.Life != Life() || ImpactSequence == MAX_int64) return;
    Event.EventSeq = ++ImpactSequence;
    Event.ServerMs = Now();
    UE_LOG(LogTemp, Verbose, TEXT("GHImpact pawn=%s life=%d seq=%lld instance=%d press=%d source=%d segment=%d encounter=%d outcome=%d reason=%d applied=%d ms=%lld"),
        *Pawn->GetName(), Event.Life, Event.EventSeq, Event.Instance, Event.OriginPress, int32(Event.Source),
        Event.Segment, Event.Encounter, int32(Event.Outcome), int32(Event.Reason), Event.Applied, Event.ServerMs);
    // 击败广播可能同步换控。个人反馈只发给原操作者，已生效的公共命中仍对旁观者可见。
    if (Event.Matches(*Pawn) && Pawn->GetNetConnection()) ClientImpact(Event);
    if (Event.Outcome != EGHImpactOutcome::Miss && Event.Outcome != EGHImpactOutcome::Cancelled &&
        Event.Outcome != EGHImpactOutcome::Evaded)
    {
        Event.Control = 0;
        MulticastImpact(Event);
    }
}

void UGHActions::ClientImpact_Implementation(const FGHImpactEvent& Event)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    // 生命属性可能晚于回执到达，由表现层等待对应生命。控制期不同则直接丢弃。
    if (GetNetMode() == NM_Client && Pawn->MatchesControl(Event.Control) && Event.Life >= Life())
        Impact.Broadcast(*Pawn, Event);
}

void UGHActions::MulticastImpact_Implementation(const FGHImpactEvent& Event)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() == NM_Client && !Pawn->IsLocallyControlled()) Impact.Broadcast(*Pawn, Event);
}
