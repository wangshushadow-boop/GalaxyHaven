#include "Combat/GHTrainingBeast.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeastAI.h"
#include "Components/PrimitiveComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Journey/GHJourney.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include <gametools/combat/strike.hpp>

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
    const auto* Spec = Game ? Game->Catalogs().Quests().FindMonster(Id) : nullptr;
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
    return Game ? Game->Catalogs().Quests().FindMonster(DefinitionId) : nullptr;
}

bool AGHTrainingBeast::ChangeMonster(int32 Id)
{
    if (!HasAuthority() || !Brain || Id == DefinitionId || Generation == MAX_int32 ||
        (CurrentPhase != EGHBeastPhase::Idle && CurrentPhase != EGHBeastPhase::Alert) ||
        HitPoints != LifeHealth || !Participants.IsEmpty()) return false;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Next = Game ? Game->Catalogs().Quests().FindMonster(Id) : nullptr;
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
    return bMelee || Character->GetWorld()->GetTimeSeconds() < RangedUntil ? Character : nullptr;
}

void AGHTrainingBeast::ApplyRangedReaction(FVector Direction, uint8 Tier)
{
    // 训练兽固定在营地，只暂停反击节奏，不移动训练点。
    const double Now = GetWorld()->GetTimeSeconds();
    if (StaggerUntil > 0. && Now < StaggerUntil + .35) return;
    StaggerUntil = Now + (Tier == 2 ? .36 : Tier == 1 ? .21 : .14);
}

void AGHTrainingBeast::ApplyHit(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit,
    EGHImpactSource Source)
{
    const bool bRanged = IsRanged(Source);
    HitPoints = Hit.after.hp;
    if (Hit.applied || Hit.absorbed)
    {
        const int32 Index = Participants.AddUnique(FParticipant{&Character, Character.Actions().Life(), !bRanged});
        auto& Member = Participants[Index];
        if (bRanged) Member.RangedUntil = GetWorld()->GetTimeSeconds() +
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
        const bool bRangedCredit = Player.RangedUntil > GetWorld()->GetTimeSeconds() &&
            FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation()) <= RewardSq;
        if (bRangedCredit || (Player.bMelee && CanReach(*Pawn))) Eligible.Add(Pawn);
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
        const bool bRanged = Player.RangedUntil > GetWorld()->GetTimeSeconds();
        const double Range = bRanged ? GH::Debug::Read(GetWorld(), EGHParam::TrainAggro) : 0.;
        const bool bVisible = Consider(Pawn, Player.bMelee ? FMath::Max(MeleeRange, Range) : Range);
        const double Distance = FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation());
        if (!bVisible || Distance > FMath::Square(MeleeRange)) Player.bMelee = false;
        if (Player.bMelee || (bVisible && bRanged && Distance <=
            FMath::Square(GH::Debug::Read(GetWorld(), EGHParam::TrainCounter)))) Targets.Add(Player);
        return !Player.bMelee && !bRanged;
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

FGHTrainingSnapshot AGHTrainingBeast::CounterRules() const
{
    if (Warning) return Warning.GetValue();
    FGHTrainingSnapshot Rules(GetWorld());
    if (const auto* Monster = Definition()) Rules.CounterPower = Monster->Power;
    return Rules;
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
        const bool bRanged = Entry.RangedUntil > GetWorld()->GetTimeSeconds() &&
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
