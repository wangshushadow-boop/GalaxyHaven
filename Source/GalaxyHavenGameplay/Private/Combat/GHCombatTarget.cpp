#include "Combat/GHCombatTarget.h"
#include "Planet/GHPlanetCatalog.h"
#include "Combat/GHCombatTargets.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include <gametools/combat/target.hpp>

void UGHCombatTargets::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Spawn = GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UGHCombatTargets::Register));
}

void UGHCombatTargets::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    Actors.Reset();
    for (auto* Actor : TActorRange<AActor>(&World)) Register(Actor);
}

void UGHCombatTargets::Deinitialize()
{
    GetWorld()->RemoveOnActorSpawnedHandler(Spawn);
    Actors.Reset();
    Super::Deinitialize();
}

void UGHCombatTargets::Register(AActor* Actor)
{
    if (Cast<IGHCombatTarget>(Actor)) Actors.Add(Actor);
}

void UGHCombatTargets::Visit(TFunctionRef<void(AActor&, IGHCombatTarget&)> Callback)
{
    // 受击回调可触发重入、死亡和召唤。固定本轮上界，新目标从下一次查询开始参与。
    const bool bNested = bVisiting;
    TGuardValue<bool> Guard(bVisiting, true);
    bool bStale = false;
    const int32 End = Actors.Num();
    for (int32 I = 0; I < End && I < Actors.Num(); ++I)
    {
        auto* Actor = Actors[I].Get();
        if (auto* Target = Cast<IGHCombatTarget>(Actor)) Callback(*Actor, *Target);
        else bStale = true;
    }
    if (bStale && !bNested) Actors.RemoveAll([](const auto& Actor){ return !Actor.IsValid(); });
}

bool IGHCombatTarget::SettleContact(const AActor& Actor, int32 Generation)
{
    return SettleEffects() && IsValid(&Actor) && Encounter() == Generation;
}

static bool Accepts(const AActor& Actor, const IGHCombatTarget& Target, const AGHPlanetCharacter& Pawn,
    const FGHTargetScope* Scope)
{
    return IsValid(&Pawn) && &Actor != &Pawn && Actor.GetWorld() == Pawn.GetWorld() &&
        (!Pawn.IsCombatAI() || Actor.IsA<AGHWildBeast>()) &&
        Target.Health() > 0 && Target.Encounter() > 0 && Target.AllowsTarget(Pawn, Scope) &&
        !GH::Planet::Protected(*Actor.GetWorld(), Actor.GetActorLocation());
}

void GH::Combat::VisitEligible(const AGHPlanetCharacter& Pawn, const FGHTargetScope* Scope,
    TFunctionRef<void(AActor&, IGHCombatTarget&)> Visit)
{
    if (!IsValid(&Pawn) || !Pawn.GetWorld()) return;
    auto* Registry = Pawn.GetWorld()->GetSubsystem<UGHCombatTargets>();
    if (!Registry) return;
    Registry->Visit([&](AActor& Actor, IGHCombatTarget& Target)
    {
        if (Accepts(Actor, Target, Pawn, Scope)) Visit(Actor, Target);
    });
}

int32 GH::Combat::Generation(const AActor* Actor)
{
    const auto* Target = IsValid(Actor) ? Cast<IGHCombatTarget>(Actor) : nullptr;
    return Target ? Target->Encounter() : 0;
}

AGHWildBeast* GH::Combat::IncomingBite(const AGHPlanetCharacter& Pawn)
{
    // 先防最早落下的一击。同刻沿用近战的距离、稳定编号排序。
    using namespace gametools::combat;
    AGHWildBeast* Best = nullptr;
    std::optional<TargetRank> Rank;
    VisitEligible(Pawn, nullptr, [&](AActor& Actor, IGHCombatTarget& Target)
    {
        auto* Beast = Cast<AGHWildBeast>(&Actor);
        if (!Beast || Beast->Phase() != EGHWildPhase::Windup || !Beast->FocusedOn(Pawn)) return;
        const TargetRank Next{0, FVector::DistSquared(Pawn.GetActorLocation(), Actor.GetActorLocation()), Target.TargetId()};
        if (Best && (Beast->BiteTime() > Best->BiteTime() ||
            (Beast->BiteTime() == Best->BiteTime() && !prefer_target(Next, Rank)))) return;
        if (Beast->CheckBite(Pawn) != EGHMissReason::None) return;
        Best = Beast;
        Rank = Next;
    });
    return Best;
}

IGHCombatTarget* GH::Combat::Eligible(AActor* Actor, const AGHPlanetCharacter& Pawn, const FGHTargetScope* Scope)
{
    auto* Target = IsValid(Actor) ? Cast<IGHCombatTarget>(Actor) : nullptr;
    return Target && Accepts(*Actor, *Target, Pawn, Scope) ? Target : nullptr;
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
