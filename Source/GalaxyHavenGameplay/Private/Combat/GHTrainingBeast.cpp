#include "Combat/GHTrainingBeast.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeastAI.h"
#include "Components/PrimitiveComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Journey/GHJourney.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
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
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickInterval = .1f;
}

AGHTrainingBeast* AGHTrainingBeast::SpawnNear(AGHPlanetCharacter& Character, int32 Id)
{
    if (!Character.HasAuthority()) return nullptr;
    UWorld* World = Character.GetWorld();
    const auto* Game = World->GetGameState<AGHGalaxyGameState>();
    const auto* Spec = Game ? Game->GetQuestCatalog().FindMonster(Id) : nullptr;
    if (!Spec || Spec->bWild) return nullptr;
    const FVector Start = Character.GetActorLocation();
    const FVector Up = (Start - GH::Planet::HomeCenter).GetSafeNormal();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TrainingLanding), true, &Character);
    double SpawnDistance = GH::Debug::Read(World, EGHParam::TrainSpawn);
#if WITH_DEV_AUTOMATION_TESTS
    // 两位射手仍在营地接取委托，只有这一场改变召唤点到玩家的水平距离。
    if (FParse::Param(FCommandLine::Get(), TEXT("GHArcheryParty"))) SpawnDistance = 2000.;
#endif
    // 限定在有现成碰撞的地表，避开地基、遮挡与陡坡。
    for (int32 I = 0; I < 12; ++I)
    {
        const FVector ProbeDirection = Character.GetActorForwardVector().RotateAngleAxis(I * 30., Up);
        const FVector Probe = Start + ProbeDirection * SpawnDistance;
        FHitResult Ground;
        if (!World->LineTraceSingleByChannel(Ground, Probe + Up * 300., Probe - Up * 600., ECC_Visibility, Query) ||
            !Ground.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Ground.ImpactNormal) < .8)
            continue;
        const FVector Normal = (Ground.ImpactPoint - GH::Planet::HomeCenter).GetSafeNormal();
        const FVector Position = Ground.ImpactPoint + Normal * 85.;
        if (World->LineTraceTestByChannel(Start + Up * 50., Position, ECC_Visibility, Query)) continue;
        const FRotator Facing = FRotationMatrix::MakeFromZX(Normal, Start - Position).Rotator();
        const FTransform Transform(Facing, Position);
        auto* Beast = World->SpawnActorDeferred<AGHTrainingBeast>(StaticClass(), Transform);
        if (!Beast) return nullptr;
        Beast->DefinitionId = Id;
        Beast->FinishSpawning(Transform);
        return IsValid(Beast) ? Beast : nullptr;
    }
    return nullptr;
}

const FGHMonsterDefinition* AGHTrainingBeast::Definition() const
{
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    return Game ? Game->GetQuestCatalog().FindMonster(DefinitionId) : nullptr;
}

bool AGHTrainingBeast::ChangeMonster(int32 Id)
{
    if (!HasAuthority() || !Brain || Id == DefinitionId || Generation == MAX_int32 ||
        (CurrentPhase != EGHBeastPhase::Idle && CurrentPhase != EGHBeastPhase::Alert) ||
        HitPoints != LifeHealth || !Participants.IsEmpty()) return false;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Next = Game ? Game->GetQuestCatalog().FindMonster(Id) : nullptr;
    if (!Next || Next->bWild) return false;

    // 近战已绑定遭遇代次，箭矢按飞行轨迹即时求交。营地射手的箭落定后才能换目标。
    for (const auto* Arrow : TActorRange<AGHArrow>(GetWorld()))
    {
        if (Arrow->Stopped()) continue;
        const auto* Shooter = Cast<AGHPlanetCharacter>(Arrow->GetInstigator());
        if (Shooter && CanReceiveArrow(*Shooter)) return false;
    }
    DefinitionId = Id;
    ++Generation;
    HitPoints = LifeHealth = Next->Health;
    Warning.Reset();
    ForceNetUpdate();
    return true;
}

void AGHTrainingBeast::BeginPlay()
{
    Super::BeginPlay();
    if (!HasAuthority())
    {
        Appeared.Broadcast(*this);
        return;
    }
    const auto* Monster = Definition();
    if (!Monster || Monster->bWild)
    {
        Destroy();
        return;
    }
    HitPoints = LifeHealth = Monster->Health;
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
    if (Health() && GetWorld()->GetTimeSeconds() < StaggerUntil) return;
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
    DOREPLIFETIME(AGHTrainingBeast, CurrentPhase);
    DOREPLIFETIME(AGHTrainingBeast, DefinitionId);
    DOREPLIFETIME(AGHTrainingBeast, LifeHealth);
    DOREPLIFETIME(AGHTrainingBeast, VolleyCount);
}

bool AGHTrainingBeast::CanReceiveArrow(const AGHPlanetCharacter& Shooter) const
{
    if (HasAuthority() && !Brain) return false;
    const auto* PC = Shooter.GetController();
    const auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
    const auto* Camp = Journal ? Journal->State().Camp.Get() : nullptr;
    return IsValid(Camp) && Camp->Beast == this;
}

bool AGHTrainingBeast::CanReach(const AGHPlanetCharacter& Character) const
{
    return (!HasAuthority() || Brain) && HasSight(Character, GH::Debug::Read(GetWorld(),EGHParam::TrainingRangeCm));
}

AGHPlanetCharacter* AGHTrainingBeast::FParticipant::Get() const
{
    auto* Character = Pawn.Get();
    if (!Character || !Character->IsPlayerControlled() || Character->Health() <= 0 ||
        Character->Actions().Life() != Life) return nullptr;
    return bMelee || Character->GetWorld()->GetTimeSeconds() < ArrowUntil ? Character : nullptr;
}

void AGHTrainingBeast::HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
{
    ApplyHit(Character, Hit, false);
}

void AGHTrainingBeast::HitByArrow(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
{
    ApplyHit(Character, Hit, true);
}

void AGHTrainingBeast::ApplyRangedReaction(FVector Direction, uint8 Tier)
{
    // 训练兽固定在营地，只暂停反击节奏，不移动训练点。
    const double Now = GetWorld()->GetTimeSeconds();
    if (StaggerUntil > 0. && Now < StaggerUntil + .35) return;
    StaggerUntil = Now + (Tier == 2 ? .36 : Tier == 1 ? .21 : .14);
}

void AGHTrainingBeast::ApplyHit(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit, bool bArrow)
{
    HitPoints = Hit.after.hp;
    if (Hit.applied || Hit.absorbed)
    {
        const int32 Index = Participants.AddUnique(FParticipant{&Character, Character.Actions().Life(), !bArrow});
        auto& Member = Participants[Index];
        if (bArrow) Member.ArrowUntil = GetWorld()->GetTimeSeconds() +
            GH::Debug::Read(GetWorld(), EGHParam::TrainContribution) * .001;
        else Member.bMelee = true;
    }
    UE_LOG(LogTemp, Verbose, TEXT("Training strike encounter=%d serial=%d applied=%d hp=%d down=%d"),
        Generation, Character.Actions().AuthorityFrame().Serial, Hit.applied, HitPoints, Hit.downed_now);
    ForceNetUpdate();
    if (!Hit.downed_now) return;

    TArray<AGHPlanetCharacter*> Eligible;
    // 飞行期间射手可能已离开现场。补刀者和其他贡献者按同一时刻的距离与生命代次结算。
    const double RewardSq = FMath::Square(GH::Debug::Read(GetWorld(), EGHParam::TrainReward));
    for (const auto& Player : Participants)
    {
        auto* Pawn = Player.Get();
        if (!Pawn) continue;
        const bool bArrowCredit = Player.ArrowUntil > GetWorld()->GetTimeSeconds() &&
            FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation()) <= RewardSq;
        if (bArrowCredit || (Player.bMelee && CanReach(*Pawn))) Eligible.Add(Pawn);
    }
    Participants.Reset();
    Targets.Reset();
    // 不推进时钟，让状态树立即中断预警或反击，再发布击败事件。
    FStateTreeExecutionContext Context(*this, *Brain->Tree, Brain->Data);
    Context.Tick(0.f);
    Defeated.Broadcast(*this, Eligible);
}

void AGHTrainingBeast::SensePlayers()
{
    Focus.Reset();
    Targets.Reset();
    double Closest = TNumericLimits<double>::Max();
    const double MeleeRange = GH::Debug::Read(GetWorld(), EGHParam::TrainingRangeCm);
    const auto Consider = [&](AGHPlanetCharacter* Candidate, double Range)
    {
        if (!IsValid(Candidate) || !HasSight(*Candidate, Range)) return false;
        const double Distance = FVector::DistSquared(Candidate->GetActorLocation(), GetActorLocation());
        if (Distance < Closest)
        {
            Focus = Candidate;
            Closest = Distance;
        }
        return true;
    };
    // 失去视线立即撤销本轮反击。射手可在贡献有效期内回到射界，但必须重新经历完整预警。
    Participants.RemoveAll([&](FParticipant& Player)
    {
        auto* Pawn = Player.Get();
        if (!Pawn) return true;
        const bool bArcher = Player.ArrowUntil > GetWorld()->GetTimeSeconds();
        const double Range = bArcher ? GH::Debug::Read(GetWorld(), EGHParam::TrainAggro) : 0.;
        const bool bVisible = Consider(Pawn, Player.bMelee ? FMath::Max(MeleeRange, Range) : Range);
        const double Distance = FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation());
        if (!bVisible || Distance > FMath::Square(MeleeRange)) Player.bMelee = false;
        if (Player.bMelee || (bVisible && bArcher && Distance <=
            FMath::Square(GH::Debug::Read(GetWorld(), EGHParam::TrainCounter)))) Targets.Add(Player);
        return !Player.bMelee && !bArcher;
    });
    Warned.RemoveAll([&](FParticipant& Player)
    {
        const auto* Current = Targets.FindByKey(Player);
        if (Current) Player = *Current; // 同一生命续期后，已发出的预警沿用新截止时间。
        return !Current;
    });
    if (!Focus.IsValid())
    {
        for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
            if (auto* Controller = It->Get()) Consider(Cast<AGHPlanetCharacter>(Controller->GetPawn()), MeleeRange);
    }
    if (Focus.IsValid())
    {
        const FVector Aim = Focus->GetActorLocation() - GetActorLocation();
        if (!Aim.IsNearlyZero()) SetActorRotation(FRotationMatrix::MakeFromZX(GetActorUpVector(), Aim).Rotator());
    }
}

void AGHTrainingBeast::StartWarning()
{
    Warned = Targets;
    // 预警时锁定攻防系数。是否穿着护甲、实际方向和动作仍在接触时复核。
    const auto* Monster = Definition();
    if (!Monster)
    {
        Warned.Reset();
        return;
    }
    Warning.Emplace(GetWorld()).CounterPower = Monster->Power;
}

void AGHTrainingBeast::Retaliate()
{
    if (Warned.IsEmpty())
    {
        Warning.Reset();
        return;
    }
    if (VolleyCount < MAX_int32) ++VolleyCount;
    // 记录每轮出招。命中瞬间按服务端动作复核闪避，闪避不清除参战资格。
    for (const auto& Entry : Warned)
    {
        auto* Player = Entry.Get();
        if (!Player) continue;
        const bool bRanged = Entry.ArrowUntil > GetWorld()->GetTimeSeconds() &&
            HasSight(*Player, GH::Debug::Read(GetWorld(), EGHParam::TrainCounter));
        if (!bRanged && !(Entry.bMelee && CanReach(*Player))) continue;
        Player->ReceiveCounterattack(*this);
    }
    Warned.Reset();
    Warning.Reset();
    Participants.RemoveAll([](const auto& Entry) { return !Entry.Get(); });
}

void AGHTrainingBeast::Respawn()
{
    if (Generation == MAX_int32) return;
    const auto* Monster = Definition();
    if (!Monster) return;
    ++Generation;
    StaggerUntil = 0.;
    HitPoints = LifeHealth = Monster->Health;
    ForceNetUpdate();
}

void AGHPlanetCharacter::ReceiveCounterattack(const AGHBeast& Beast)
{
    using namespace gametools::attributes;
    using namespace gametools::combat;
    if (!HasAuthority() || Health() <= 0) return;
    if (GH::Debug::Enabled() && Actions().InvincibleLife == Actions().Life()) return;
    const auto* Training = Cast<AGHTrainingBeast>(&Beast);
    const bool bPractice = Training && UGHTrainingRules::PracticeEnabled();
    const auto Rules = Training && Training->Warning ? Training->Warning.GetValue() : FGHTrainingSnapshot(GetWorld());
    const auto* Wild = Cast<AGHWildBeast>(&Beast);
    const auto* Monster = Training && !Training->Warning ? Training->Definition() : nullptr;
    const int32 Power = Wild ? Wild->BitePower() : Monster ? Monster->Power : Rules.CounterPower;
    const int32 GearDefense = bPractice && Rules.ArmorDefense >= 0 ? Rules.ArmorDefense : GH::Defaults::ArmorDefense;
    const bool bArmor = (Hands().Worn() & (1u << 1)) != 0;
    const Modifier Gear[]{{ModifierKind::Flat, bArmor ? GearDefense : 0}};
    const auto Armor = evaluate(0, Gear, 0, 100);
    if (Armor.status != ValueStatus::Success) return;

    auto& Moves = Actions();
    const auto& Frame = Moves.AuthorityFrame();
    const int64 Age = Moves.Now() - Frame.StartedMs;
    // 野怪和训练兽共用正面判定，普通持剑防御不依赖训练模式。
    const bool bGuard = Frame.Motion == EGHMotion::Guard && Age >= 0 && Age < Frame.DurationMs &&
        (Frame.bSword ? HeldItem() == EGHHeldItem::Sword : bPractice);
    // 已获准的防御沿用快照。配置无效时拒绝新招，普通反击仍按基准值结算。
    const FGHGuardRules DefaultGuard;
    const auto& Guard = bGuard ? Moves.Guard : Rules.Guard.Valid() ? Rules.Guard : DefaultGuard;
    const bool bFront = bGuard && Guard.Covers(GetActorLocation() - GH::Planet::HomeCenter,
        GetActorForwardVector(), Beast.GetActorLocation() - GetActorLocation());
    float Phase = 0.f;
    const bool bEvading = (GetTraversal(&Phase) == EGHTraversal::Roll && Phase >= .12f && Phase <= .82f) ||
        Moves.Current() == EGHMotion::Dash;
    const int32 Energy = Stamina();
    const int32 Poise = !bPractice ? 0 : Moves.Poise == INDEX_NONE ? Guard.InitialPoise : Moves.Poise;
    const Defense State{bEvading, bFront, bGuard && Age < Frame.ParryMs, bGuard, Energy, Poise};
    const int32 GuardCost = GH::Debug::Enabled() && Moves.InfiniteStaminaLife == Moves.Life() ? 0 : Guard.StaminaCost;
    const Impact Force = bPractice || bGuard ?
        Impact{true, true, GuardCost, Guard.ReductionBp, Guard.PoiseDamage} : Impact{};
    const DamagePart Parts[]{{Power, Armor.value}};
    const auto Result = resolve_contact({Parts}, {Health()}, State, Force);
    const auto& Hit = Result.hit;
    if (Hit.status != HitStatus::Success) return;

    if (bPractice)
    {
        auto& Report = Moves.Counter;
        Report.Volley = Training->Counterattacks();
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
    // 在破防或倒地清空动作之前保存攻守身份。预警不产生实击反馈。
    const FVector Direction = Beast.GetActorLocation() - GetActorLocation();
    auto Event = FGHImpactEvent::Contact(*this, Beast, EGHImpactSource::Counter,
        GetActorLocation() + Direction.GetSafeNormal() * GetCapsuleComponent()->GetScaledCapsuleRadius(), Direction);
    Event.Damage(Hit);
    using Outcome = EGHImpactOutcome;
    switch (PublicOutcome(Result.outcome))
    {
    case EGHDefenseOutcome::Evaded: Event.Outcome = Outcome::Evaded; break;
    case EGHDefenseOutcome::Blocked: Event.Outcome = Outcome::Blocked; break;
    case EGHDefenseOutcome::Parried: Event.Outcome = Outcome::Parried; break;
    case EGHDefenseOutcome::GuardBroken: Event.Outcome = Outcome::GuardBroken; break;
    default: break;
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
        const float Delay = float(GH::Debug::Read(GetWorld(),EGHParam::RespawnMs) / 1000.);
        GetWorldTimerManager().SetTimer(ReturnTimer, this, &AGHPlanetCharacter::ReturnToLanding, Delay, false);
    }
    Moves.PublishImpact(Event);
    ForceNetUpdate();
}

void AGHPlanetCharacter::ReturnToLanding()
{
    if (!HasAuthority() || Health() || Actions().LifeId == MAX_int32) return;
    GetWorldTimerManager().ClearTimer(ReturnTimer);
    if (DebugSprint() != 0.f) SetDebugSprint(0.f);
    ++Actions().LifeId;
    Actions().Poise = INDEX_NONE;
    Actions().Counter = {};
    // 在原安全落点附近重新检查地表，避开交战后新建的墙体、被挖空的落点和玩家。
    const FVector Origin = LandingPose.GetLocation();
    const FVector Up = (Origin - GH::Planet::HomeCenter).GetSafeNormal();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TrainingReturn), true, this);
    for (int32 I = 0; I <= 16; ++I)
    {
        const FVector ProbeDirection = LandingPose.GetRotation().GetRightVector().RotateAngleAxis(45 * I, Up);
        const FVector Base = Origin + ProbeDirection * (I == 0 ? 0. : I <= 8 ? 220. : 500.);
        FHitResult Ground;
        if (!GetWorld()->LineTraceSingleByChannel(Ground, Base + Up * 1000., Base - Up * 1000., ECC_Visibility, Query) ||
            Up.Dot(Ground.ImpactNormal) < .8) continue;
        if (TeleportTo(Ground.ImpactPoint + Up * 102., LandingPose.Rotator())) break;
    }
    Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), float(GH::Debug::Read(GetWorld(),EGHParam::HealthLimit)));
    GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    ForceNetUpdate();
}
