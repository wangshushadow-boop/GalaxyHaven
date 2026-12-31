#include "Action/GHActions.h"
#include "Planet/GHPlanetCatalog.h"
#include "Combat/GHCombatTarget.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/combat/hit_window.hpp>

bool UGHActions::StartTraining(EGHMotion Move, AActor& Actor)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.HasAuthority() || !Pawn.IsPlayerControlled() || bCommittingMelee || !UGHTrainingRules::PracticeEnabled() ||
        (Move != EGHMotion::Guard && Move != EGHMotion::MultiHit)) return false;
    const auto* Target = GH::Combat::Eligible(&Actor, Pawn);
    if (Authoritative.PressId || Authoritative.QueuedId || !Allows(Move) ||
        Pawn.HeldItem() != EGHHeldItem::Empty || !Target || !Target->CanReach(Pawn))
        return false;

    FGHMultiHitRules MultiHit;
    auto Frame = Next(Move);
    if (Move == EGHMotion::Guard)
    {
        const auto Rules = FGHGuardRules::Read(GetWorld());
        if (!Rules.Valid()) return false;
        Guard = Rules;
        Frame.DurationMs = Guard.DurationMs;
        Frame.ParryMs = Guard.ParryMs;
    }
    else
    {
        MultiHit = FGHMultiHitRules::Read(GetWorld());
        if (!MultiHit.Valid()) return false;
        Frame.DurationMs = MultiHit.DurationMs;
        Frame.EvadeFromMs = MultiHit.EvadeFromMs;
        Frame.First = MultiHit.First;
        Frame.Second = MultiHit.Second;
    }
    if (Active.Instance)
    {
        const int32 Serial = Authoritative.Serial;
        const int32 Encounter = Target->Encounter();
        AdvanceMelee(Now(), true);
        if (!IsValid(this) || !IsValid(&Pawn) || Authoritative.Serial != Serial ||
            !GH::Combat::Eligible(&Actor, Pawn) || Target->Encounter() != Encounter || !Target->CanReach(Pawn)) return false;
    }
    Publish(Frame);
    if (Move == EGHMotion::MultiHit)
    {
        Swing.Serial = Authoritative.Serial;
        Swing.Life = LifeId;
        Swing.Rules = MultiHit;
        Swing.Targets.Add(FSwingTarget{&Actor, Target->Encounter()});
        RefreshTickEnabled();
    }
    Pawn.Hands().StopUse();
    return true;
}

// 翻滚、滑铲只结算切换时刻之前的接触。倒地或失控直接 Clear，不补算任何旧攻击。
void UGHActions::InterruptForEvade()
{
    if (!GetOwner()->HasAuthority()) return;
    if (Swing.Serial) AdvanceSwing();
    if (Active.Instance) AdvanceMelee(Now(), true);
    Clear();
}

void UGHActions::AdvanceSwing()
{
    using namespace gametools::combat;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.HasAuthority() || !Swing.Serial || bCommittingMelee) return;
    const int32 Serial = Swing.Serial;
    const auto CheckSwing = [&]
    {
        if (!IsValid(this) || !IsValid(&Pawn) || Swing.Serial != Serial) return false;
        if (Authoritative.Motion == EGHMotion::MultiHit && Authoritative.Serial == Serial &&
            !GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation()) &&
            LifeId == Swing.Life && Pawn.IsPlayerControlled() && Pawn.Health() > 0 &&
            Pawn.GetTraversal() == EGHTraversal::None && !Pawn.Mount().IsMounted() &&
            Pawn.HeldItem() == EGHHeldItem::Empty) return true;
        Clear();
        return false;
    };
    if (!CheckSwing()) return;

    // 不能用 Current() 判断尾帧，低帧率下可能一次跨过两个窗口甚至整个动作。
    const auto& Rules = Swing.Rules;
    const int64 End = FMath::Min<int64>(Now() - Authoritative.StartedMs, Rules.DurationMs);
    if (End <= Swing.ProgressMs) return;
    const HitWindow Windows[]{{Rules.First.X, Rules.First.Y}, {Rules.Second.X, Rules.Second.Y}};
    HitSlice Slices[2];
    const auto Result = collect_hit_slices(Windows, Rules.DurationMs, Swing.ProgressMs, End, Slices);
    if (Result.status != WindowStatus::Success)
    {
        Clear();
        return;
    }
    Swing.ProgressMs = End;
    TGuardValue<bool> Committing(bCommittingMelee, true);
    // 同一帧跨过两段也只推进一次燃烧。目标和遭遇代次在 TrySegment 逐个复核。
    if (Result.count && GH::Combat::PrepareSight(*GetWorld()) && !CheckSwing()) return;
    for (size_t I = 0; I < Result.count; ++I)
    {
        // 首轮使用固定接触点。每个非空切片重新检查可达性，遮挡不消耗本段机会。
        for (auto& Target : Swing.Targets)
        {
            TrySegment(Target, Slices[I].segment);
            if (Swing.Serial != Serial) return; // 击败广播可能中断动作
        }
    }
    if (End == Rules.DurationMs)
    {
        Swing = {};
        RefreshTickEnabled();
    }
}

bool UGHActions::TrySegment(FSwingTarget& Target, uint32 Segment)
{
    const uint8 Bit = uint8(1u << Segment);
    if (Target.HitMask & Bit) return false;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* Actor = Target.Actor.Get();
    auto* Receiver = GH::Combat::Eligible(Actor, Pawn);
    const int32 Serial = Swing.Serial;
    const int32 Generation = Target.Encounter;
    if (!Receiver || Receiver->Encounter() != Generation || !Receiver->CanReach(Pawn) ||
        !Receiver->SettleContact(*Actor, Generation) || !IsValid(this) || Swing.Serial != Serial ||
        !GH::Combat::Eligible(Actor, Pawn)) return false;

    auto Event = FGHImpactEvent::Contact(Pawn, *Actor, EGHImpactSource::Practice, Actor->GetActorLocation(),
        Pawn.GetActorLocation() - Actor->GetActorLocation());
    Event.Segment = uint8(Segment);
    Target.HitMask |= Bit;
    if (!Receiver->Strike(Pawn, Swing.Rules.Power, Event, 0))
    {
        if (IsValid(this) && Swing.Serial == Serial) Target.HitMask &= ~Bit;
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("Training multi life=%d serial=%d encounter=%d segment=%u applied=%d hp=%d down=%d"),
        Event.Life, Serial, Generation, Segment, Event.Applied, IsValid(Actor) ? Receiver->Health() : 0, Event.bDowned);
    if (IsValid(&Pawn)) PublishImpact(Event);
    return true;
}
