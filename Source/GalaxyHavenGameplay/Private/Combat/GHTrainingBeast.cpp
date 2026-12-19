#include "Combat/GHTrainingBeast.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHBeastAI.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "TimerManager.h"
#include <gametools/attributes/value.hpp>
#include <gametools/combat/damage.hpp>

AGHTrainingBeast::FOnDefeated AGHTrainingBeast::Defeated;
AGHTrainingBeast::FOnAppeared AGHTrainingBeast::Appeared;

AGHTrainingBeast::AGHTrainingBeast()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Body")));
    bReplicates = true;
    SetReplicateMovement(true);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickInterval = .1f;
}

AGHTrainingBeast* AGHTrainingBeast::SpawnNear(AGHPlanetCharacter& Character)
{
    if (!Character.HasAuthority()) return nullptr;
    UWorld* World = Character.GetWorld();
    const FVector Start = Character.GetActorLocation();
    const FVector Up = (Start - GH::Planet::HomeCenter).GetSafeNormal();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TrainingLanding), true, &Character);
    // 限定在有现成碰撞的地表，避开地基、遮挡与陡坡。
    for (int32 I = 0; I < 12; ++I)
    {
        const FVector Side = Character.GetActorForwardVector().RotateAngleAxis(I * 30., Up);
        const FVector Probe = Start + Side * 450.;
        FHitResult Ground;
        if (!World->LineTraceSingleByChannel(Ground, Probe + Up * 300., Probe - Up * 600., ECC_Visibility, Query) ||
            !Ground.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Ground.ImpactNormal) < .8)
            continue;
        const FVector Normal = (Ground.ImpactPoint - GH::Planet::HomeCenter).GetSafeNormal();
        const FVector Position = Ground.ImpactPoint + Normal * 85.;
        if (World->LineTraceTestByChannel(Start + Up * 50., Position, ECC_Visibility, Query)) continue;
        const FRotator Facing = FRotationMatrix::MakeFromZX(Normal, Start - Position).Rotator();
        return World->SpawnActor<AGHTrainingBeast>(Position, Facing);
    }
    return nullptr;
}

void AGHTrainingBeast::BeginPlay()
{
    Super::BeginPlay();
    if (!HasAuthority())
    {
        Appeared.Broadcast(*this);
        return;
    }
    const FString Path = FString(GH::Combat::TrainingTree) + TEXT(".ST_TrainingBeast");
    UStateTree* Tree = LoadObject<UStateTree>(nullptr, *Path);
    if (!Tree || !Tree->IsReadyToRun() || !Cast<UGHBeastSchema>(Tree->GetSchema()))
    {
        UE_LOG(LogTemp, Error, TEXT("训练兽状态树不可用 %s"), *Path);
        return;
    }
    Brain = NewObject<UGHBeastBrain>(this);
    Brain->Tree = Tree;
    FStateTreeExecutionContext Context(*this, *Tree, Brain->Data);
    if (Context.Start() != EStateTreeRunStatus::Running)
    {
        UE_LOG(LogTemp, Error, TEXT("无法启动训练兽状态树 %s"), *Path);
        Brain = nullptr;
        return;
    }
    SetActorTickEnabled(true);
}

void AGHTrainingBeast::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Brain) return;
    FStateTreeExecutionContext Context(*this, *Brain->Tree, Brain->Data);
    if (Context.Tick(DeltaSeconds) != EStateTreeRunStatus::Running)
    {
        UE_LOG(LogTemp, Error, TEXT("训练兽状态树意外终止"));
        SetActorTickEnabled(false);
    }
}

void AGHTrainingBeast::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Brain)
    {
        FStateTreeExecutionContext Context(*this, *Brain->Tree, Brain->Data);
        Context.Stop();
    }
    Super::EndPlay(Reason);
}

void AGHTrainingBeast::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHTrainingBeast, HitPoints);
    DOREPLIFETIME(AGHTrainingBeast, Generation);
    DOREPLIFETIME(AGHTrainingBeast, CurrentPhase);
    DOREPLIFETIME(AGHTrainingBeast, VolleyCount);
}

bool AGHTrainingBeast::CanReach(const AGHPlanetCharacter& Character) const
{
    if (!Character.IsPlayerControlled() || Character.Health() <= 0 || Character.GetWorld() != GetWorld() ||
        FVector::DistSquared(Character.GetActorLocation(), GetActorLocation()) > FMath::Square(1500.)) return false;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TrainingStrike), true, &Character);
    const FVector Eye = Character.GetActorLocation() + Character.GetActorUpVector() * 50.;
    return !GetWorld()->LineTraceTestByChannel(Eye, GetActorLocation(), ECC_Visibility, Query);
}

bool AGHPlanetCharacter::TryAttack(AGHTrainingBeast* Target, int32 Power)
{
    if (!HasAuthority() || !IsValid(Target) || !Target->Brain || !Target->Health() ||
        GetTraversal() != EGHTraversal::None || Power < 20 || Power > 60 ||
        !CanStrike(Power) || !Target->CanReach(*this)) return false;
    OnStrike(Power);
    Target->HitBy(*this, Power);
    return true;
}

void AGHTrainingBeast::HitBy(AGHPlanetCharacter& Character, int32 Power)
{
    const auto Hit = gametools::combat::resolve_hit(Power, 0, false, 15000, 0, HitPoints);
    HitPoints = Hit.hp_after;
    Participants.AddUnique(&Character);
    MulticastStrike(Character.GetActorLocation(), false);
    ForceNetUpdate();
    if (!Hit.downed_now) return;

    TArray<AGHPlanetCharacter*> Eligible;
    for (const auto& Player : Participants)
    {
        if (Player.IsValid() && CanReach(*Player.Get())) Eligible.Add(Player.Get());
    }
    Participants.Reset();
    // 不推进时钟，让状态树立即中断预警或反击，再发布击败事件。
    FStateTreeExecutionContext Context(*this, *Brain->Tree, Brain->Data);
    Context.Tick(0.f);
    Defeated.Broadcast(*this, Eligible);
}

void AGHTrainingBeast::SensePlayers()
{
    Focus.Reset();
    double Closest = TNumericLimits<double>::Max();
    const auto Consider = [&](AGHPlanetCharacter* Candidate)
    {
        if (!IsValid(Candidate) || !CanReach(*Candidate)) return false;
        const double Distance = FVector::DistSquared(Candidate->GetActorLocation(), GetActorLocation());
        if (Distance < Closest)
        {
            Focus = Candidate;
            Closest = Distance;
        }
        return true;
    };
    // 优先面向最近的参与者。附近玩家只能触发警戒，不能凭距离取得战利品。
    Participants.RemoveAll([&](const auto& Player) { return !Consider(Player.Get()); });
    Warned.RemoveAll([&](const auto& Player) { return !Participants.Contains(Player); });
    if (Participants.IsEmpty())
    {
        for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
            if (auto* Controller = It->Get()) Consider(Cast<AGHPlanetCharacter>(Controller->GetPawn()));
    }
    if (Focus.IsValid())
    {
        const FVector Aim = Focus->GetActorLocation() - GetActorLocation();
        if (!Aim.IsNearlyZero()) SetActorRotation(FRotationMatrix::MakeFromZX(GetActorUpVector(), Aim).Rotator());
    }
}

void AGHTrainingBeast::Retaliate()
{
    if (Warned.IsEmpty()) return;
    if (VolleyCount < MAX_int32) ++VolleyCount;
    // 记录每轮出招。命中瞬间按服务端动作复核闪避，闪避不清除参战资格。
    for (const auto& Player : Warned)
    {
        if (!Player.IsValid() || !CanReach(*Player.Get())) continue;
        MulticastStrike(Player->GetActorLocation(), true);
        float Phase = 0.f;
        if ((Player->GetTraversal(&Phase) == EGHTraversal::Roll && Phase >= .12f && Phase <= .82f) ||
            Player->Actions().Current() == EGHMotion::Dash) continue;
        Player->ReceiveCounterattack();
    }
    Warned.Reset();
    Participants.RemoveAll([](const auto& Player)
    {
        return !Player.IsValid() || Player->Health() == 0;
    });
}

void AGHTrainingBeast::Respawn()
{
    if (Generation == MAX_int32) return;
    ++Generation;
    HitPoints = MaxHealth;
    ForceNetUpdate();
}

void AGHTrainingBeast::MulticastStrike_Implementation(FVector_NetQuantize10 PlayerPosition, bool bCounterattack)
{
    if (GetNetMode() == NM_Client) Strike.Broadcast(PlayerPosition, bCounterattack);
}

void AGHPlanetCharacter::ReceiveCounterattack()
{
    using namespace gametools::attributes;
    const bool bArmor = (Hands().Worn() & (1u << 1)) != 0;
    const Modifier Gear[]{{ModifierKind::Flat, bArmor ? 2 : 0}};
    const auto Defense = evaluate(0, Gear, 0, 100);
    const auto Hit = gametools::combat::resolve_hit(12, Defense.value, false, 15000, 0, Health());
    Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), Hit.hp_after);
    if (Hit.downed_now)
    {
        CancelActions();
        GetCharacterMovement()->DisableMovement();
        GetWorldTimerManager().SetTimer(ReturnTimer, this, &AGHPlanetCharacter::ReturnToLanding, 2.f, false);
    }
    ForceNetUpdate();
}

void AGHPlanetCharacter::ReturnToLanding()
{
    // 在原安全落点附近重新检查地表，避开交战后新建的墙体、被挖空的落点和玩家。
    const FVector Origin = LandingPose.GetLocation();
    const FVector Up = (Origin - GH::Planet::HomeCenter).GetSafeNormal();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TrainingReturn), true, this);
    for (int32 I = 0; I <= 16; ++I)
    {
        const FVector Side = LandingPose.GetRotation().GetRightVector().RotateAngleAxis(45 * I, Up);
        const FVector Base = Origin + Side * (I == 0 ? 0. : I <= 8 ? 220. : 500.);
        FHitResult Ground;
        if (!GetWorld()->LineTraceSingleByChannel(Ground, Base + Up * 1000., Base - Up * 1000., ECC_Visibility, Query) ||
            Up.Dot(Ground.ImpactNormal) < .8) continue;
        if (TeleportTo(Ground.ImpactPoint + Up * 102., LandingPose.Rotator())) break;
    }
    Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 100);
    GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    ForceNetUpdate();
}
