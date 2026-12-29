#include "Combat/GHTrainingBeast.h"
#include "Combat/GHArrow.h"
#include "Combat/GHArrowTicks.h"
#include "Combat/GHBeastAI.h"
#include "Combat/GHMonsterCatalog.h"
#include "Components/PrimitiveComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Players/GHPlayerSession.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rewards/GHContribution.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"

AGHTrainingBeast::FOnDefeated AGHTrainingBeast::Defeated;
AGHTrainingBeast::FOnAppeared AGHTrainingBeast::Appeared;

namespace
{
    AGHTrainingBeast* CampBeast(const AGHPlanetCharacter& Pawn)
    {
        const auto* PC = Pawn.GetController();
        const auto* Journal = PC ? PC->FindComponentByClass<UGHPlayerSession>() : nullptr;
        const auto* Camp = Journal ? Journal->State().Camp.Get() : nullptr;
        auto* Training = IsValid(Camp) ? Camp->Beast.Get() : nullptr;
        return IsValid(Training) ? Training : nullptr;
    }

    const FGHMonsterDefinition* CampMonster(const UWorld* World, int32 Id)
    {
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        const auto* Monster = Game ? Game->Catalogs().Monsters().Find(Id) : nullptr;
        return Monster && Monster->Site == EGHMonsterSite::Camp ? Monster : nullptr;
    }
}

FGHTrainingEncounter::FGHTrainingEncounter(const AGHPlanetCharacter& Pawn)
    : Beast(CampBeast(Pawn)), Generation(Beast.IsValid() ? Beast->Encounter() : 0)
{
}

AGHTrainingBeast* FGHTrainingEncounter::Resolve(const AGHPlanetCharacter& Pawn) const
{
    auto* Target = Beast.Get();
    return Target && Target->Encounter() == Generation && CampBeast(Pawn) == Target ? Target : nullptr;
}

AGHTrainingBeast::AGHTrainingBeast()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickInterval = .1f;
}

EGHResult AGHTrainingBeast::SpawnNear(AGHPlanetCharacter& Character, int32 Id, int32 InitialEncounter,
    AGHTrainingBeast*& OutBeast)
{
    if (!Character.HasAuthority() || InitialEncounter <= 0) return EGHResult::Invalid;
    UWorld* World = Character.GetWorld();
    if (!CampMonster(World, Id)) return EGHResult::Missing;
    const auto& Planet = World->GetGameState<AGHGalaxyGameState>()->Planet();
    auto* Scene = Planet.Scene();
    if (!Scene || !Scene->IsReady()) return EGHResult::NotReady;
    const FVector Start = Character.GetActorLocation();
    const auto& Coordinates = Planet.Frame();
    const FVector Up = Coordinates.UpAt(Start);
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
        const FVector Top = Probe + Up * 300., Bottom = Probe - Up * 600.;
        FHitResult Ground;
        if (!Scene->EnsureSight(Top, Bottom, 1.) ||
            !World->LineTraceSingleByChannel(Ground, Top, Bottom, ECC_Visibility, Query) ||
            !Ground.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Ground.ImpactNormal) < .8)
            continue;
        const FVector Normal = Coordinates.UpAt(Ground.ImpactPoint);
        const FVector Position = Ground.ImpactPoint + Normal * 85.;
        if (!GH::Combat::HasSightLine(*World, GH::Combat::PlayerEye(Start, Up), Position, Query)) continue;
        const FRotator Facing = FRotationMatrix::MakeFromZX(Normal, Start - Position).Rotator();
        const FTransform Transform(Facing, Position);
        auto* Beast = World->SpawnActorDeferred<AGHTrainingBeast>(StaticClass(), Transform);
        if (!Beast) return EGHResult::NotReady;
        Beast->DefinitionId = Id;
        Beast->Generation = InitialEncounter;
        Beast->FinishSpawning(Transform);
        // 召唤是同步提交。世界尚未进入 BeginPlay 时也不能发布未启动的训练兽。
        if (!IsValid(Beast)) return EGHResult::NotReady;
        if (!Beast->Brain)
        {
            Beast->Destroy();
            return EGHResult::NotReady;
        }
        OutBeast = Beast;
        return EGHResult::Success;
    }
    return EGHResult::NoTarget;
}

const FGHMonsterDefinition* AGHTrainingBeast::Definition() const
{
    return CampMonster(GetWorld(), DefinitionId);
}

bool AGHTrainingBeast::ChangeMonster(int32 Id)
{
    if (!HasAuthority() || !Brain || Id == DefinitionId || Generation == MAX_int32 ||
        (CurrentPhase != EGHBeastPhase::Idle && CurrentPhase != EGHBeastPhase::Alert) ||
        HitPoints != LifeHealth || !Participants.IsEmpty()) return false;
    const auto* Next = CampMonster(GetWorld(), Id);
    if (!Next) return false;

    // 即使攻击已绑定遭遇，主动换种仍须等营地射手的箭落定。
    for (const auto* Arrow : TActorRange<AGHArrow>(GetWorld()))
    {
        if (Arrow->Stopped()) continue;
        const auto* Shooter = Cast<AGHPlanetCharacter>(Arrow->GetInstigator());
        if (Shooter && CampBeast(*Shooter) == this) return false;
    }
    ClearPoison();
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
    if (!Monster)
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
        Destroy();
        return;
    }
    Brain = NewObject<UGHBeastBrain>(this);
    Brain->Tree = Tree;
    FStateTreeExecutionContext Context(*this, *Tree, Brain->Data);
    if (Context.Start() != EStateTreeRunStatus::Running)
    {
        UE_LOG(LogTemp, Error, TEXT("无法启动训练兽状态树 %s"), *Path);
        Brain = nullptr;
        Destroy();
        return;
    }
    SetActorTickEnabled(true);
}

void AGHTrainingBeast::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Brain) return;
    if (Health() && GetWorld()->GetTimeSeconds() < StaggerUntil) return;
    if (GH::Combat::PrepareSight(*GetWorld()) && (!IsValid(this) || !Brain)) return;
    // 感知和反击都会移除过期贡献。在状态树外先结清旧跳，倒地后仍由状态树推进复活。
    if (Health() && !SettlePoison()) return;
    if (!TickBrain(DeltaSeconds)) Destroy();
}

bool AGHTrainingBeast::TickBrain(float DeltaSeconds)
{
    FStateTreeExecutionContext Context(*this, *Brain->Tree, Brain->Data);
    if (Context.Tick(DeltaSeconds) == EStateTreeRunStatus::Running) return true;
    UE_LOG(LogTemp, Error, TEXT("训练兽状态树意外终止，释放营地目标 monster=%d encounter=%d"), DefinitionId, Generation);
    return false;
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

bool AGHTrainingBeast::CanReceiveArrow(const AGHPlanetCharacter& Shooter, const FGHTrainingEncounter* Training) const
{
    if (HasAuthority() && !Brain) return false;
    return (Training ? Training->Resolve(Shooter) : CampBeast(Shooter)) == this;
}

bool AGHTrainingBeast::CanReach(const AGHPlanetCharacter& Character) const
{
    return (!HasAuthority() || Brain) && HasSight(Character, GH::Debug::Read(GetWorld(),EGHParam::TrainingRangeCm));
}

AGHTrainingBeast::FParticipant::FParticipant(AGHPlanetCharacter& Character, bool bMeleeHit)
    : Pawn(&Character), Controller(Character.GetController()), Life(Character.Actions().Life()), bMelee(bMeleeHit)
{
}

AGHPlanetCharacter* AGHTrainingBeast::FParticipant::ControlledPawn() const
{
    auto* Character = Pawn.Get();
    return Character && Character->IsPlayerControlled() && Character->GetController() == Controller.Get() &&
        Character->Health() > 0 ? Character : nullptr;
}

AGHPlanetCharacter* AGHTrainingBeast::FParticipant::Get() const
{
    auto* Character = ControlledPawn();
    if (!Character || Character->Actions().Life() != Life) return nullptr;
    return bMelee || Character->GetWorld()->GetTimeSeconds() < RangedUntil ? Character : nullptr;
}

void AGHTrainingBeast::ApplyRangedReaction(FVector Direction, uint8 Tier)
{
    // 训练兽固定在营地，只暂停反击节奏，不移动训练点。
    const double Now = GetWorld()->GetTimeSeconds();
    if (StaggerUntil > 0. && Now < StaggerUntil + .35) return;
    StaggerUntil = Now + (Tier == 2 ? .36 : Tier == 1 ? .21 : .14);
}

void AGHTrainingBeast::RecordHit(AGHPlanetCharacter& Character, int32 Applied, bool bRanged)
{
    const int32 Index = Participants.AddUnique(FParticipant{Character, !bRanged});
    auto& Member = Participants[Index];
    if (bRanged)
    {
        // 与毒跳共用毫秒时间轴，恰好到期的跳点不再享有远程贡献。
        const int64 DurationMs = int64(GH::Debug::Read(GetWorld(), EGHParam::TrainContribution));
        Member.RangedUntil = (GH::Archery::TimeMs(*GetWorld()) + DurationMs) / 1000.;
    }
    else Member.bMelee = true;
    UE_LOG(LogTemp, Verbose, TEXT("Training strike encounter=%d serial=%d applied=%d hp=%d down=%d"),
        Generation, Character.Actions().AuthorityFrame().Serial, Applied, HitPoints, !HitPoints);
    ForceNetUpdate();
}

void AGHTrainingBeast::NotifyDefeat(AGHPlanetCharacter&, double DefeatTime)
{
    TArray<AGHPlanetCharacter*> Eligible;
    // 贡献时限按致命伤时刻判断，控制权、生命代次和距离按结算现场复核。
    const double RewardSq = FMath::Square(GH::Debug::Read(GetWorld(), EGHParam::TrainReward));
    for (const auto& Player : Participants)
    {
        auto* Pawn = Player.ControlledPawn();
        if (!Pawn) continue;
        const int32 Life = Pawn->Actions().Life();
        const bool bRangedCredit = GH::Rewards::HasCredit(Player.Life, Life,
            DefeatTime, Player.RangedUntil, GH::Rewards::EDeadline::Exclusive,
            FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation()), RewardSq);
        if (bRangedCredit || (Player.bMelee && Player.Life == Life && CanReach(*Pawn))) Eligible.Add(Pawn);
    }
    Participants.Reset();
    Targets.Reset();
    // 不推进时钟，让状态树立即中断预警或反击，再发布击败事件。
    const bool bRunning = TickBrain(0.f);
    // 即使倒地转换失败，也要在营地释放本次遭遇前结算已经生效的致命伤。
    Defeated.Broadcast(*this, Eligible);
    if (!bRunning && IsValid(this)) Destroy();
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

FGHCounterInput AGHTrainingBeast::CounterInput() const
{
    auto Rules = Warning ? *Warning : FGHTrainingSnapshot(GetWorld());
    if (!Warning)
    {
        if (const auto* Monster = Definition()) Rules.CounterPower = Monster->Power;
    }
    FGHCounterInput Input{Rules.CounterPower, Rules.Guard, {}, VolleyCount};
    if (UGHTrainingRules::PracticeEnabled()) Input.PracticeArmor = Rules.ArmorDefense;
    return Input;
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
    if (bResolvingVolley || Health() <= 0) return;
    if (Warned.IsEmpty())
    {
        Warning.Reset();
        return;
    }
    // 先取走本轮名单，避免同步受击回调重复出招或把新参与者带入本轮。
    TGuardValue<bool> Resolving(bResolvingVolley, true);
    const auto Pending = MoveTemp(Warned);
    const int32 Before = Encounter();
    if (VolleyCount < MAX_int32) ++VolleyCount;
    for (const auto& Entry : Pending)
    {
        auto* Player = Entry.Get();
        if (!Player) continue;
        const bool bRanged = Entry.RangedUntil > GetWorld()->GetTimeSeconds() &&
            HasSight(*Player, GH::Debug::Read(GetWorld(), EGHParam::TrainCounter));
        if (!bRanged && !(Entry.bMelee && CanReach(*Player))) continue;
        Player->ReceiveCounterattack(*this);
        if (!IsValid(this) || !Health() || Encounter() != Before) return;
    }
    Warning.Reset();
    Participants.RemoveAll([](const auto& Entry) { return !Entry.Get(); });
}

void AGHTrainingBeast::Respawn()
{
    if (Generation == MAX_int32) return;
    const auto* Monster = Definition();
    if (!Monster) return;
    ClearPoison();
    ++Generation;
    StaggerUntil = 0.;
    HitPoints = LifeHealth = Monster->Health;
    ForceNetUpdate();
}
