#include "Planet/GHWildlife.h"
#include "Components/PrimitiveComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Journey/GHJourneyService.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "TimerManager.h"

namespace
{
    using GH::Planet::HomeCenter;
    constexpr float StepSeconds = .1f;
    constexpr double Height = AGHWildBeast::BodyHeight;
    constexpr double Clearance = 54.;
    using Phase = EGHWildPhase;

    float PatrolSpeed(const UWorld* World, FRandomStream& Random)
    {
        return Random.FRandRange(float(GH::Debug::Read(World, EGHParam::WildSpeedLow)),
            float(GH::Debug::Read(World, EGHParam::WildSpeedHigh)));
    }

    // 沿当地径向投影。只认有碰撞的地表，不把屋顶、角色或坠落的岩块当作地面。
    bool Ground(UWorld& World, const FVector& Up, double Start, double End, FVector& Point, double MinUp = .88)
    {
        FHitResult Hit;
        if (!World.LineTraceSingleByObjectType(Hit, HomeCenter + Up * Start, HomeCenter + Up * End,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(WildGround), true)) ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Hit.ImpactNormal.Dot(Up) < MinUp) return false;
        Point = Hit.ImpactPoint + Up * Height;
        return true;
    }
}

void UGHWildlife::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_DedicatedServer) return;
    if (auto* State = World.GetGameState<AGHGalaxyGameState>())
        State->OnHomeGenerationFinished.AddUObject(this, &ThisClass::Start);
}

void UGHWildlife::Start()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Home = State ? State->GetHomeScene() : nullptr;
    if (!Home || !Home->IsReady() || Scene.IsValid()) return;
    const int32 SpeciesCount = State->GetQuestCatalog().WildMonsterIds.Num();
    if (!SpeciesCount) return;
    Scene = Home;
    Home->OnDestroyed.AddDynamic(this, &ThisClass::Stop);
    Radius = State->GetHomeTerrain()->Radius() * 100.;
    Random.Initialize(int32(FGuid::NewGuid().A));
    const FGuid Seed = FGuid::NewGuid();
    LootSeed = (uint64(Seed.A) << 32) | Seed.B;
    FirstSpecies = Random.RandRange(0, SpeciesCount - 1);
    bTrace = FParse::Param(FCommandLine::Get(), TEXT("GHTraceWildlife"));
#if WITH_DEV_AUTOMATION_TESTS
    // 固定靶场必须排除随机游荡的兽进入弹道或近战选敌范围。野外实战使用独立场景。
    if (FParse::Param(FCommandLine::Get(), TEXT("GHArcheryRange"))) return;
    bPeaceful = FParse::Param(FCommandLine::Get(), TEXT("GHWildPeace"));
    bFightTest = FParse::Param(FCommandLine::Get(), TEXT("GHWildCombatTest"));
    bArcheryTest = FParse::Param(FCommandLine::Get(), TEXT("GHWildArchery"));
    Warmup = 0;
    if (bFightTest || bArcheryTest)
    {
        FirstSpecies = 0;
        Random.Initialize(426);
    }
#endif
    GetWorld()->GetTimerManager().SetTimer(Timer, this, &ThisClass::Advance, StepSeconds, true);
}

void UGHWildlife::OnDefeated(AGHWildBeast& Beast, AGHPlanetCharacter& Killer)
{
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* PC = Killer.GetController();
    auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
    const auto* Identity = Killer.GetPlayerState();
    if (!Game || !Identity || !Session || PC->GetPawn() != &Killer || DefeatSerial == MAX_int32) return;
    // 各只野兽的生命代次会重复，按本世界内的击败次序分配独立票号。
    if (FGHJourneyService::GrantDefeat(*Session, Game->GetQuestCatalog(), Beast.MonsterId(),
        ++DefeatSerial, Identity->GetPlayerId(), LootSeed, true))
        PC->ForceNetUpdate();
}

void UGHWildlife::Stop(AActor* DestroyedScene)
{
    GetWorld()->GetTimerManager().ClearTimer(Timer);
    for (const auto& Walker : Herd)
        if (Walker.Beast.IsValid()) Walker.Beast->Destroy();
    Herd.Reset();
    Scene.Reset();
}

bool UGHWildlife::Clear(const FVector& Point, const AGHWildBeast* Self, double Spacing) const
{
    for (const auto& Walker : Herd)
    {
        const auto* Other = Walker.Beast.Get();
        if (Other && Other != Self && FVector::DistSquared(Point, Other->GetActorLocation()) < Spacing * Spacing)
            return false;
    }
    return true;
}

bool UGHWildlife::Place(FWalker& Walker, int32 Index, const APawn* Near)
{
    auto* Beast = Walker.Beast.Get();
    if (Beast && Beast->Health() > 0) return false;
    auto& World = *GetWorld();
    for (int32 Attempt = 0; Attempt < 32; ++Attempt)
    {
        FVector Up = Random.VRand();
        // 首批两只优先出现在首位玩家附近。周围没有空地时继续在全球采样。
        if (Beast)
        {
            // 只有死亡复活时才在原领地重新选点。
            Up = (Walker.Home - HomeCenter + Up * (Attempt * 40.)).GetSafeNormal();
        }
#if WITH_DEV_AUTOMATION_TESTS
        else if (bArcheryTest && Near)
        {
            // 从角色前方向两侧寻找约 21 米外的可见落点，保留实际地表、遮挡和飞行时间。
            const double Yaw = ((Attempt + 1) / 2) * (Attempt % 2 ? 11.25 : -11.25);
            const FVector Forward = Near->GetActorForwardVector().RotateAngleAxis(Yaw, Near->GetActorUpVector());
            Up = (Near->GetActorLocation() - HomeCenter + Forward * 2150.).GetSafeNormal();
        }
#endif
        else if (Near && Attempt < 16)
        {
            const FVector Side = Near->GetActorForwardVector().RotateAngleAxis(
                Random.FRandRange(-75.f, 75.f), Near->GetActorUpVector());
            Up = (Near->GetActorLocation() - HomeCenter + Side * Random.FRandRange(1200.f, 2200.f)).GetSafeNormal();
#if WITH_DEV_AUTOMATION_TESTS
            if (bFightTest && Index == 0)
                Up = (Near->GetActorLocation() - HomeCenter - Near->GetActorRightVector() * 700.).GetSafeNormal();
#endif
        }
        FVector Point;
        if (!Ground(World, Up, Radius + 2000., Radius - 1800., Point) || !Clear(Point, Beast, Beast ? 210. : 800.)) continue;
        if (World.OverlapBlockingTestByChannel(Point, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(Clearance), FCollisionQueryParams(SCENE_QUERY_STAT(WildSpawn), true))) continue;
        FVector Heading = Random.VRand();
#if WITH_DEV_AUTOMATION_TESTS
        if (bArcheryTest && Near)
        {
            const FVector Start = Near->GetActorLocation() + Near->GetActorUpVector() * 40.;
            Heading = Point - Near->GetActorLocation();
            // 单个可见点可能位于狭窄山脊，前后都没有可走的地面。预检游荡及追击路段。
            const FVector Tangent = FVector::VectorPlaneProject(Heading, Up).GetSafeNormal();
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(WildArchery), true, Near);
            bool Passable = true;
            for (int32 Offset = -640; Offset <= 200; Offset += 40)
            {
                const FVector Along = (Point - HomeCenter + Tangent * Offset).GetSafeNormal();
                FVector Sample;
                if (!Ground(World, Along, Radius + 2000., Radius - 1800., Sample) ||
                    World.LineTraceTestByChannel(Start, Sample, ECC_Visibility, Query))
                {
                    Passable = false;
                    break;
                }
            }
            if (!Passable) continue;
        }
#endif
        const auto Facing = FRotationMatrix::MakeFromZX(Up, Heading).Rotator();
        if (!Beast)
        {
            const auto* Game = World.GetGameState<AGHGalaxyGameState>();
            if (!Game || Game->GetQuestCatalog().WildMonsterIds.IsEmpty()) return false;
            const auto& Species = Game->GetQuestCatalog().WildMonsterIds;
            const FTransform Transform(Facing, Point);
            Beast = World.SpawnActorDeferred<AGHWildBeast>(AGHWildBeast::StaticClass(), Transform);
            if (!Beast) return false;
            Beast->Number = uint8(Index + 1);
            Beast->DefinitionId = Species[(FirstSpecies + Index) % Species.Num()];
            Beast->Defeated.BindUObject(this, &ThisClass::OnDefeated);
            Beast->FinishSpawning(Transform);
            if (!IsValid(Beast)) return false;
            Walker.Beast = Beast;
            Walker.Home = Point;
        }
        else
        {
            const auto* Species = Beast->Definition();
            if (!Species) return false;
            Beast->SetActorLocationAndRotation(Point, Facing);
            ++Beast->Generation;
            Beast->LifeHealth = Species->Health;
            Beast->SetPhase(Phase::Roam);
        }
        Walker.FallSpeed = 0.;
        Walker.LostSteps = 0;
        Walker.Steps = Random.RandRange(30, 75);
        Walker.Speed = PatrolSpeed(&World, Random);
        Walker.Turn = 0.;
#if WITH_DEV_AUTOMATION_TESTS
        if (bArcheryTest && Near)
        {
            Walker.Speed = 60.;
            Walker.Steps = 100;
            UE_LOG(LogTemp, Display, TEXT("WildArchery spawn range=%.1f"), FVector::Dist(Point, Near->GetActorLocation()));
        }
#endif
        return true;
    }
    return false;
}

// 游荡、追击和回程都沿当地切平面前进，每一步使用实际地表和前方碰撞。
bool UGHWildlife::Step(FWalker& Walker, FVector Forward, double Stride, bool bPush)
{
    auto& Beast = *Walker.Beast.Get();
    const FVector Start = Beast.GetActorLocation();
    const double Distance = FVector::Dist(Start, HomeCenter) - Height;
    const FVector NextUp = (Start - HomeCenter + Forward * Stride).GetSafeNormal();
    FVector Next;
    if (!Ground(*GetWorld(), NextUp, Distance + 30., Distance - 30., Next)) return false;
    // 射手可在领地外激怒野怪，但追击和绕障都不能越界。调小领地后仍允许回程。
    const double Limit = FMath::Square(GH::Debug::Read(GetWorld(), EGHParam::WildLeash));
    if (FVector::DistSquared(Next, Walker.Home) > FMath::Max(Limit, FVector::DistSquared(Start, Walker.Home)) ||
        !Clear(Next, &Beast, 210.) ||
        GetWorld()->SweepTestByChannel(Start, bPush ? Next : Next + Forward * 40., FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(Clearance), FCollisionQueryParams(SCENE_QUERY_STAT(WildStep), true)))
        return false;
    const FVector Facing = bPush ? Beast.GetActorForwardVector() : Forward;
    Beast.SetActorLocationAndRotation(Next, FRotationMatrix::MakeFromZX(NextUp, Facing).ToQuat());
    return true;
}

// 按累计进度补齐本步。首个 AI 更新跨过整个硬直时也只移动一次。
bool UGHWildlife::AdvancePush(FWalker& Walker, double Now)
{
    auto& Beast = *Walker.Beast.Get();
    auto& Push = Beast.Push;
    if (!Beast.StaggerUntil || Push.Encounter != Beast.Encounter()) return false;
    const double T = FMath::Clamp((Now - Push.Started) / (Beast.StaggerUntil - Push.Started), 0., 1.);
    const double Goal = Push.Distance * T * (2. - T);
    while (Goal - Push.Moved > UE_KINDA_SMALL_NUMBER)
    {
        const FVector Up = (Beast.GetActorLocation() - HomeCenter).GetSafeNormal();
        const FVector Direction = FVector::VectorPlaneProject(Push.Direction, Up).GetSafeNormal();
        const double Length = FMath::Min(Push.Step, Goal - Push.Moved);
        if (Direction.IsNearlyZero() || !Step(Walker, Direction, Length, true))
        {
            UE_LOG(LogTemp, Verbose, TEXT("GHControl blocked id=%d moved=%.1f"), Beast.GetNumber(), Push.Moved);
            Push.Distance = 0.;
            break;
        }
        Push.Moved += Length;
    }
    if (Now < Beast.StaggerUntil) return true;
    UE_LOG(LogTemp, Verbose, TEXT("GHControl end id=%d moved=%.1f elapsed=%.3f"),
        Beast.GetNumber(), Push.Moved, Now - Push.Started);
    Beast.StaggerUntil = 0.;
    Beast.ForceNetUpdate();
    return false;
}

bool UGHWildlife::Approach(FWalker& Walker, FVector Goal, double Stride)
{
    auto& Beast = *Walker.Beast.Get();
    const FVector Up = Beast.GetActorUpVector();
    const FVector Direction = FVector::VectorPlaneProject(Goal - Beast.GetActorLocation(), Up).GetSafeNormal();
    if (Direction.IsNearlyZero()) return false;
    for (double Angle : {0., 40., -40., 75., -75.})
        if (Step(Walker, Direction.RotateAngleAxis(Angle, Up), Stride)) return true;
    return false;
}

void UGHWildlife::Walk(FWalker& Walker)
{
    auto& Beast = *Walker.Beast.Get();
    const FVector Up = Beast.GetActorUpVector();
    const double Angle = FMath::Clamp(Walker.Turn, -13., 13.);
    const FVector Forward = Beast.GetActorForwardVector().RotateAngleAxis(Angle, Up);
    Walker.Turn -= Angle;

    // 每步重新建立切平面，跨越极点时沿用上一步的前向。转大弯时先原地转身。
    const double Stride = FMath::Abs(Walker.Turn) > 30. ? 0. : Walker.Speed * StepSeconds;
    if (Step(Walker, Forward, Stride))
    {
        if (--Walker.Steps <= 0)
        {
            Walker.Steps = Random.RandRange(35, 110);
            Walker.Turn = Random.FRandRange(-105.f, 105.f);
            Walker.Speed = PatrolSpeed(GetWorld(), Random);
        }
        return;
    }

    if (FMath::Abs(Walker.Turn) < 1.) Walker.Turn = Random.RandRange(0, 1) ? 120. : -120.;
    Beast.SetActorRotation(FRotationMatrix::MakeFromZX(Up, Forward).ToQuat());
}

void UGHWildlife::Simulate(FWalker& Walker, TConstArrayView<AGHPlanetCharacter*> Players)
{
    auto& Beast = *Walker.Beast.Get();
    const double Now = GetWorld()->GetTimeSeconds();
    const double Age = Now - Beast.PhaseStart;
    if (Beast.Phase() == Phase::Down)
    {
        if (Age >= Beast.PhaseDuration && Beast.Encounter() < MAX_int32 &&
            Now >= Walker.RetryAt && !Place(Walker, Beast.GetNumber() - 1, nullptr))
            Walker.RetryAt = Now + 1.;
        return;
    }

    // 脚下有向上的地表就能站定战斗。出生和迈步仍使用原来的坡度限制。
    const FVector Start = Beast.GetActorLocation();
    const double Floor = FVector::Distance(HomeCenter, Start) - Height;
    FVector Here;
    const FVector Up = (Start - HomeCenter).GetSafeNormal();
    if (!Ground(*GetWorld(), Up, Floor + 30., Floor - 30., Here, UE_KINDA_SMALL_NUMBER))
    {
        // 真正失去支撑时取消本轮扑咬，落地后再重新索敌和预警。
        if (Beast.Phase() != Phase::Return) Beast.SetPhase(Phase::Return);
        Walker.LostSteps = 0;
        // 只沿当地重力向下找第一层地面。陡壁、坑底和无法行走的位置都不能触发换点。
        FHitResult Below;
        if (Floor > 0. && GetWorld()->LineTraceSingleByObjectType(Below, HomeCenter + Up * (Floor + 30.), HomeCenter,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(WildFall), true)))
        {
            const double Gap = Below.Distance - 30.;
            if (!Below.bStartPenetrating && Gap > .1)
            {
                const double Gravity = FMath::Abs(GetWorld()->GetGravityZ());
                const double Drop = (Walker.FallSpeed + .5 * Gravity * StepSeconds) * StepSeconds;
                Walker.FallSpeed = Drop >= Gap ? 0. : Walker.FallSpeed + Gravity * StepSeconds;
                Beast.SetActorLocation(Start - Up * FMath::Min(Gap, Drop));
                return;
            }
        }
        Walker.FallSpeed = 0.;
        return;
    }
    Walker.FallSpeed = 0.;
    if (!Here.Equals(Start, .1)) Beast.SetActorLocation(Here);
    const double FromHome = FVector::Distance(Here, Walker.Home);
    const double Leash = GH::Debug::Read(GetWorld(), EGHParam::WildLeash);
    const double BiteRange = GH::Debug::Read(GetWorld(), EGHParam::WildBite);
    const auto InTerritory = [&](const FVector& Point)
    {
        return FromHome <= Leash && FVector::DistSquared(Walker.Home, Point) <= Leash * Leash;
    };
    // 回巢与游荡共用感知。掉进深坑后即使超出领地，也能在原地自卫。
    const auto FindVisible = [&](double Range)
    {
        AGHPlanetCharacter* Best = nullptr;
        for (auto* Player : Players)
        {
            const FVector Point = Player->GetActorLocation();
            const double Limit = InTerritory(Point) ? Range : FMath::Min(Range, BiteRange);
            if (!Beast.HasSight(*Player, Limit)) continue;
            Best = Player;
            Range = FVector::Distance(Here, Point);
        }
        return Best;
    };
    if (Beast.Phase() == Phase::Roam || Beast.Phase() == Phase::Return)
    {
        if (auto* Best = FindVisible(GH::Debug::Read(GetWorld(), EGHParam::WildDetection)))
        {
            Walker.LostSteps = 0;
            Beast.SetPhase(Phase::Chase, Best);
            return;
        }
    }
    if (Beast.Phase() == Phase::Return)
    {
        if (FromHome < 160.)
        {
            Walker.LostSteps = 0;
            Walker.Turn = Random.FRandRange(-90.f, 90.f);
            Beast.SetPhase(Phase::Roam);
        }
        else Approach(Walker, Walker.Home, GH::Debug::Read(GetWorld(), EGHParam::WildReturn) * StepSeconds);
        return;
    }
    if (Beast.Phase() == Phase::Roam)
    {
        if (FromHome > GH::Debug::Read(GetWorld(), EGHParam::WildPatrol)) Beast.SetPhase(Phase::Return);
        else
        {
            // 回巢后只在游荡时每秒恢复上限的 5%，追击和回程花掉的时间不补算。
            if (Beast.HealAfter && Now >= *Beast.HealAfter)
            {
                const int32 Gain = FMath::Max(1, Beast.LifeHealth / 20);
                Beast.HitPoints = FMath::Min(Beast.HitPoints + Gain, Beast.LifeHealth);
                if (Beast.HitPoints == Beast.LifeHealth) Beast.HealAfter.Reset();
                else Beast.HealAfter = Now + 1.;
            }
            Walk(Walker);
        }
        return;
    }

    auto* Target = Beast.Target();
    const bool Provoked = Now < Beast.ProvokedUntil;
    double LoseRange = GH::Debug::Read(GetWorld(), EGHParam::WildLose);
    if (Provoked) LoseRange = FMath::Max(LoseRange, GH::Debug::Read(GetWorld(), EGHParam::WildProvokedRange));
    const bool ValidTarget = IsValid(Target) && Target->IsPlayerControlled() && Target->Health() > 0 &&
        Target->Actions().Life() == Beast.FocusLife;
    const bool LocalTarget = ValidTarget && InTerritory(Target->GetActorLocation());
    const bool CanPursue = LocalTarget || (Provoked && FromHome <= Leash);
    // 领地外只允许近身自卫。已启动的预警和收招照常结束，避免跨过边界就重置攻击间隔。
    const double KeepRange = !CanPursue && Beast.Phase() == Phase::Chase ? FMath::Min(LoseRange, BiteRange) : LoseRange;
    if (!ValidTarget || FVector::DistSquared(Here, Target->GetActorLocation()) > KeepRange * KeepRange)
    {
        Walker.LostSteps = 0;
        Beast.SetPhase(Phase::Return);
        return;
    }

    if (Beast.StaggerUntil)
    {
        if (AdvancePush(Walker, Now)) return;
        Here = Beast.GetActorLocation();
    }
    const FVector ToPlayer = Target->GetActorLocation() - Here;
    const bool bVisible = Beast.HasSight(*Target, LoseRange);
    if (Beast.Phase() == Phase::Windup)
    {
        if (Age < Beast.PhaseDuration) return;
        // 预警期间不换人。命中瞬间按权威位置、遮挡和角色闪避重新结算。
        if (bVisible && ToPlayer.SizeSquared() <= FMath::Square(Beast.AttackRange))
        {
            Target->ReceiveCounterattack(Beast);
            UE_LOG(LogTemp, Display, TEXT("Wild bite id=%d generation=%d hp=%d"),
                Beast.GetNumber(), Beast.Encounter(), Target->Health());
        }
        Beast.SetPhase(Phase::Recover, Target);
        return;
    }
    if (Beast.Phase() == Phase::Recover)
    {
        if (Age >= Beast.PhaseDuration) Beast.SetPhase(Phase::Chase, Target);
        return;
    }
    if (bVisible && ToPlayer.SizeSquared() <= FMath::Square(BiteRange))
    {
        Walker.LostSteps = 0;
        Beast.SetActorRotation(FRotationMatrix::MakeFromZX(Beast.GetActorUpVector(), ToPlayer).ToQuat());
        Beast.SetPhase(Phase::Windup, Target);
        return;
    }
    // 中箭后短暂失去视线时只向最后一次已知位置靠近，持续遮挡仍按原时限脱战。
    if (bVisible) Beast.LastKnown = Target->GetActorLocation();
    const bool Advanced = CanPursue && (bVisible || Provoked) &&
        Approach(Walker, Beast.LastKnown, GH::Debug::Read(GetWorld(), EGHParam::WildChase) * StepSeconds);
#if WITH_DEV_AUTOMATION_TESTS
    if (bArcheryTest)
        UE_LOG(LogTemp, Display, TEXT("WildArchery chase hp=%d range=%.1f home=%.1f sight=%d advance=%d lost=%d"),
            Beast.Health(), ToPlayer.Size(), FromHome, bVisible, Advanced, Walker.LostSteps);
#endif
    // 受阻不等于丢失目标。转向可见玩家，近身的其他玩家也能触发下一轮预警。
    if (!Advanced && Players.Num() > 1)
    {
        if (auto* Near = FindVisible(BiteRange))
        {
            Walker.LostSteps = 0;
            Beast.SetPhase(Phase::Chase, Near);
            return;
        }
    }
    if (!Advanced && bVisible)
        Beast.SetActorRotation(FRotationMatrix::MakeFromZX(Beast.GetActorUpVector(), ToPlayer).ToQuat());
    if (bVisible && (Advanced || LocalTarget))
        Walker.LostSteps = 0;
    else if (++Walker.LostSteps >= 15)
    {
        Walker.LostSteps = 0;
        Beast.SetPhase(Phase::Return);
    }
}

void UGHWildlife::Advance()
{
    if (!Scene.IsValid() || !Scene->IsReady()) return;
    TArray<AGHPlanetCharacter*, TInlineAllocator<8>> Players;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        auto* Controller = It->Get();
        auto* Player = Controller ? Controller->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (Player && Player->Health() > 0) Players.Add(Player);
    }
    const APawn* First = nullptr;
    if (Herd.IsEmpty())
    {
        if (Players.IsEmpty()) return;
#if WITH_DEV_AUTOMATION_TESTS
        // 等双端自动化加载后再放出第一只，双方都能观察完整的发现和追击过程。
        if (bFightTest && (Players.Num() < 2 || ++Warmup < 120)) return;
        if (bArcheryTest)
        {
            if (Players.Num() != 2 || !Players[0]->GetPlayerState() || !Players[1]->GetPlayerState()) return;
            if (Players[0]->GetPlayerState()->GetPlayerId() > Players[1]->GetPlayerState()->GetPlayerId())
                Players.Swap(0, 1);
            if (Players[0]->HeldItem() != EGHHeldItem::Bow) return;
            Herd.SetNum(1);
            if (!Place(Herd[0], 0, Players[0])) Herd.Reset();
            return;
        }
#endif
        First = Players[0];
        Herd.SetNum(Random.RandRange(int32(GH::Debug::Read(GetWorld(), EGHParam::WildMin)),
            int32(GH::Debug::Read(GetWorld(), EGHParam::WildMax))));
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven wildlife target=%d"), Herd.Num());
    }

    TConstArrayView<AGHPlanetCharacter*> Candidates = Players;
    for (int32 I = 0; I < Herd.Num(); ++I)
    {
        auto& Walker = Herd[I];
#if WITH_DEV_AUTOMATION_TESTS
        // 旧的营地回归隔离野怪索敌，实战用例只让第一只响应，保持伤害来源确定。
        if (bPeaceful || (bFightTest && I > 0)) Candidates = {};
#endif
        if (Walker.Beast.IsValid()) Simulate(Walker, Candidates);
        else if (!Place(Walker, I, I < 2 ? First : nullptr)) continue;
        if (bTrace)
        {
            const auto& Beast = *Walker.Beast.Get();
            const FVector P = Beast.GetActorLocation();
            UE_LOG(LogTemp, Display, TEXT("Wildlife pose id=%d xyz=%.1f,%.1f,%.1f"), Beast.GetNumber(), P.X, P.Y, P.Z);
        }
    }
}
