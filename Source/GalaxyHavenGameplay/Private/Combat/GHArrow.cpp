#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/combat/strike.hpp>

AGHArrow::FOnAppeared AGHArrow::Appeared;

AGHBeast* GH::Archery::Trace(const AGHPlanetCharacter& Shooter, FVector Start,
    FVector Direction, double Length, double Radius, double& Distance)
{
    auto* World = Shooter.GetWorld();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(BowSight),true,&Shooter);
    FHitResult Wall;
    const bool Blocked = World->LineTraceSingleByChannel(Wall,Start,Start + Direction*Length,ECC_Visibility,Query);
    Distance = Blocked ? FMath::Max(0.,double(Wall.Distance)-UE_KINDA_SMALL_NUMBER) : Length;
    AGHBeast* First = nullptr;
    // 兽只在客户端有外观，服务端用球体求线段的入点，避免高速箭穿过目标或薄墙。
    for (auto* Beast : TActorRange<AGHBeast>(World))
    {
        if (!Beast->Health() || !Beast->CanReceiveArrow(Shooter)) continue;
        const FVector Delta = Beast->GetActorLocation()-Start;
        const double Along = Delta.Dot(Direction);
        if (Along < -Radius || Along > Distance+Radius) continue;
        const double Disc = Radius*Radius - (Delta - Direction*Along).SizeSquared();
        if (Disc < 0.) continue;
        const double Half = FMath::Sqrt(Disc);
        const double Hit = FMath::Max(0.,Along-Half);
        if (Along+Half < 0. || Hit >= Distance) continue;
        // 球的前缘可能从墙后探出。墙体与目标同时接触时遮挡优先。
        if (World->LineTraceTestByChannel(Start,Beast->GetActorLocation(),ECC_Visibility,Query)) continue;
        First = Beast;
        Distance = Hit;
    }
    return First;
}

AGHArrow::AGHArrow()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Tip")));
    bReplicates = true;
    PrimaryActorTick.bCanEverTick = true;
}

void AGHArrow::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHArrow,Origin,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Direction,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Speed,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Range,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Fired,COND_InitialOnly);
    DOREPLIFETIME(AGHArrow,StopAt);
}

void AGHArrow::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority()) return;
    if (const auto* Game = GetWorld()->GetGameState())
        Travel = FMath::Clamp(float((Game->GetServerWorldTimeSeconds()-Fired)*Speed),0.f,Range);
    if (Stopped()) Travel = StopAt;
    SetActorLocationAndRotation(Origin+Direction*Travel,Direction.Rotation());
    Appeared.Broadcast(*this);
}

void AGHArrow::OnRep_Stop()
{
    if (!Stopped()) return;
    Travel = StopAt;
    SetActorLocation(Origin+Direction*Travel);
    SetActorTickEnabled(false);
}

void AGHArrow::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (Stopped()) return;
    if (!HasAuthority())
    {
        Travel = FMath::Min(Range,Travel+Speed*DeltaSeconds);
        SetActorLocation(Origin+Direction*Travel);
        return;
    }

    auto* Pawn = Cast<AGHPlanetCharacter>(GetInstigator());
    if (!IsValid(Pawn) || !Pawn->IsPlayerControlled() || !Pawn->Health() || Pawn->Actions().Life()!=ShooterLife)
    {
        Destroy();
        return;
    }
    const float End = FMath::Min(Range,float((GetWorld()->GetTimeSeconds()-Fired)*Speed));
    if (End <= Travel) return;
    double Step;
    auto* Beast = GH::Archery::Trace(*Pawn,GetActorLocation(),Direction,End-Travel,Radius,Step);
    const bool Hit = Beast || Step < End-Travel;
    Travel = Hit ? Travel+float(Step) : End;
    SetActorLocation(Origin+Direction*Travel);
    if (!Hit && Travel < Range) return;

    StopAt = Travel;
    SetActorTickEnabled(false);
    ForceNetUpdate();
    SetLifeSpan(StaySeconds);
    if (!Beast) return;
    using namespace gametools::combat;
    const DamagePart Parts[]{{Power}};
    const auto Result = resolve_strike({Parts},{Beast->Health()});
    if (Result.status == HitStatus::Success)
    {
        auto Event = FGHImpactEvent::Contact(*Pawn, *Beast, EGHImpactSource::Arrow, GetActorLocation(),
            GetActorLocation() - Beast->GetActorLocation());
        Event.Instance = ShotId;
        Event.Damage(Result);
        Beast->HitByArrow(*Pawn,Result);
        if (Result.applied > 0) Pawn->Actions().PublishImpact(Event);
    }
}
