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
#include <gametools/combat/contact.hpp>

namespace
{
    EGHDefenseOutcome PublicOutcome(gametools::combat::DefenseOutcome Outcome)
    {
        using enum gametools::combat::DefenseOutcome;
        switch (Outcome)
        {
        case Evaded: return EGHDefenseOutcome::Evaded;
        case Parried: return EGHDefenseOutcome::Parried;
        case Blocked: return EGHDefenseOutcome::Blocked;
        case GuardBroken: return EGHDefenseOutcome::GuardBroken;
        case Hit: return EGHDefenseOutcome::Hit;
        default: return EGHDefenseOutcome::Inactive;
        }
    }
}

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
    using namespace gametools::combat;
    const DamagePart Parts[]{{Power}};
    const auto Hit = resolve_strike({Parts}, {Target->Health()});
    if (Hit.status != HitStatus::Success) return false;
    OnStrike(Power);
    Target->HitBy(*this, Hit);
    return true;
}

AGHPlanetCharacter* AGHTrainingBeast::FParticipant::Get() const
{
    auto* Character = Pawn.Get();
    return Character && Character->Actions().Life() == Life ? Character : nullptr;
}

void AGHTrainingBeast::HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
{
    HitPoints = Hit.after.hp;
    if (Hit.applied || Hit.absorbed)
        Participants.AddUnique(FParticipant{&Character, Character.Actions().Life()});
    UE_LOG(LogTemp, Verbose, TEXT("Training strike encounter=%d serial=%d applied=%d hp=%d down=%d"),
        Generation, Character.Actions().AuthorityFrame().Serial, Hit.applied, HitPoints, Hit.downed_now);
    MulticastStrike(Character.GetActorLocation(), false);
    ForceNetUpdate();
    if (!Hit.downed_now) return;

    TArray<AGHPlanetCharacter*> Eligible;
    for (const auto& Player : Participants)
    {
        if (auto* Pawn = Player.Get(); Pawn && CanReach(*Pawn)) Eligible.Add(Pawn);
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
    for (const auto& Entry : Warned)
    {
        auto* Player = Entry.Get();
        if (!Player || !CanReach(*Player)) continue;
        MulticastStrike(Player->GetActorLocation(), true);
        Player->ReceiveCounterattack(*this);
    }
    Warned.Reset();
    Participants.RemoveAll([](const auto& Entry)
    {
        const auto* Player = Entry.Get();
        return !Player || Player->Health() == 0;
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

void AGHPlanetCharacter::ReceiveCounterattack(const AGHTrainingBeast& Beast)
{
    using namespace gametools::attributes;
    using namespace gametools::combat;
    if (!HasAuthority() || Health() <= 0) return;
    const bool bPractice = UGHTrainingRules::PracticeEnabled();
    const auto& Rules = *GetDefault<UGHTrainingRules>();
    const bool bTuned = bPractice && Rules.CounterPower >= 0 && Rules.ArmorDefense >= 0;
    const int32 Power = bTuned ? Rules.CounterPower : UGHTrainingRules::BaseCounterPower;
    const int32 GearDefense = bTuned ? Rules.ArmorDefense : UGHTrainingRules::BaseArmorDefense;
    const bool bArmor = (Hands().Worn() & (1u << 1)) != 0;
    const Modifier Gear[]{{ModifierKind::Flat, bArmor ? GearDefense : 0}};
    const auto Armor = evaluate(0, Gear, 0, 100);
    if (Armor.status != ValueStatus::Success) return;

    auto& Moves = Actions();
    const auto& Frame = Moves.AuthorityFrame();
    const int64 Age = Moves.Now() - Frame.StartedMs;
    const bool bGuard = bPractice && Frame.Motion == EGHMotion::Guard && Age >= 0 && Age < Frame.DurationMs;
    // 已获准的举盾沿用快照。配置无效时拒绝新招，普通反击仍按基准值结算。
    const FGHGuardRules DefaultGuard;
    const auto& Guard = bGuard ? Moves.Guard : Rules.Guard.Valid() ? Rules.Guard : DefaultGuard;
    const bool bFront = bGuard && Guard.Covers(GetActorLocation() - GH::Planet::HomeCenter,
        GetActorForwardVector(), Beast.GetActorLocation() - GetActorLocation());
    float Phase = 0.f;
    const bool bEvading = (GetTraversal(&Phase) == EGHTraversal::Roll && Phase >= .12f && Phase <= .82f) ||
        Moves.Current() == EGHMotion::Dash;
    const int32 Energy = Stamina();
    const int32 Poise = !bPractice ? 0 : Moves.Poise == INDEX_NONE ? Guard.InitialPoise : Moves.Poise;
    const Defense State{bEvading, bFront, bGuard && Age < Guard.ParryMs, bGuard, Energy, Poise};
    const Impact Force = bPractice ? Impact{true, true, Guard.StaminaCost, Guard.ReductionBp, Guard.PoiseDamage} : Impact{};
    const DamagePart Parts[]{{Power, Armor.value}};
    const auto Result = resolve_contact({Parts}, {Health()}, State, Force);
    const auto& Hit = Result.hit;
    if (Hit.status != HitStatus::Success) return;

    if (bPractice)
    {
        auto& Report = Moves.Counter;
        Report.Volley = Beast.Counterattacks();
        Report.Serial = Frame.Serial;
        Report.Applied = Hit.applied;
        Report.Outcome = PublicOutcome(Result.outcome);
        Report.bStaggered = Result.reaction == Reaction::Stagger;
        Report.bDowned = Hit.downed_now;
        Moves.Poise = Result.poise_after;
        UE_LOG(LogTemp, Display, TEXT("Training counter volley=%d serial=%d outcome=%s applied=%d hp=%d down=%d"),
            Report.Volley, Report.Serial, *StaticEnum<EGHDefenseOutcome>()->GetNameStringByValue(int64(Report.Outcome)),
            Hit.applied, Hit.after.hp, Hit.downed_now);
    }
    if (Result.stamina_after != Energy)
    {
        Abilities->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), Result.stamina_after);
        StartStaminaRecovery();
    }
    if (Hit.applied) Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), Hit.after.hp);
    if (Result.reaction == Reaction::Stagger && bGuard) Moves.Clear();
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
    if (!HasAuthority() || Health() || Actions().LifeId == MAX_int32) return;
    GetWorldTimerManager().ClearTimer(ReturnTimer);
    ++Actions().LifeId;
    Actions().Poise = INDEX_NONE;
    Actions().Counter = {};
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
