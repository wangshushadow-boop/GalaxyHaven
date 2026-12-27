#include "Planet/GHWildlife.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "TimerManager.h"

namespace
{
    using GH::Planet::HomeCenter;
    using GH::AI::Ground;
    using GH::AI::WildClearance;
    using GH::AI::EPathReject;
    using GH::AI::FWildCostStep;
    using GH::AI::FWildCostTimer;
    constexpr double Height = AGHWildBeast::BodyHeight;
    constexpr double CautiousCommitSeconds = 2.;
    using Phase = EGHWildPhase;
    using GH::AI::EStep;
    using GH::AI::EWildOp;

    float PatrolSpeed(const UWorld* World, FRandomStream& Random)
    {
        return Random.FRandRange(float(GH::Debug::Read(World, EGHParam::WildSpeedLow)),
            float(GH::Debug::Read(World, EGHParam::WildSpeedHigh)));
    }
}

void UGHWildlife::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_DedicatedServer) return;
    if (auto* State = World.GetGameState<AGHGalaxyGameState>())
        State->Home().OnGenerated.AddUObject(this, &ThisClass::Start);
}

void UGHWildlife::Start()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Home = State ? State->Home().Scene() : nullptr;
    if (!Home || !Home->IsReady() || Scene.IsValid()) return;
    const int32 SpeciesCount = State->Catalogs().Quests().WildMonsterIds.Num();
    if (!SpeciesCount) return;
    FieldHunt.Start(State->Catalogs().Quests().FieldRules);
    Scene = Home;
    Home->OnDestroyed.AddDynamic(this, &ThisClass::Stop);
    Radius = State->Home().Terrain()->Radius() * 100.;
    Random.Initialize(int32(FGuid::NewGuid().A));
    FirstSpecies = Random.RandRange(0, SpeciesCount - 1);
    auto AdvanceStep = &ThisClass::Advance;
    bTrace = FParse::Param(FCommandLine::Get(), TEXT("GHTraceWildlife"));
#if !UE_BUILD_SHIPPING
    FParse::Value(FCommandLine::Get(), TEXT("GHTraceWildDecision="), TraceNumber);
    LastDecision.Reset();
#endif
#if WITH_DEV_AUTOMATION_TESTS
    // 固定靶场必须排除随机游荡的兽进入弹道或近战选敌范围。野外实战使用独立场景。
    if (FParse::Param(FCommandLine::Get(), TEXT("GHArcheryRange"))) return;
    bPeaceful = FParse::Param(FCommandLine::Get(), TEXT("GHWildPeace"));
    bFightTest = FParse::Param(FCommandLine::Get(), TEXT("GHWildCombatTest"));
    bArcheryTest = FParse::Param(FCommandLine::Get(), TEXT("GHWildArchery"));
    if (FParse::Param(FCommandLine::Get(), TEXT("GHPackHunt")))
    {
        Pack.Start(*Home, 1);
        NextAssignment = 0.;
    }
    bFieldTargets = FieldHunt.TracksAssists() && FParse::Param(FCommandLine::Get(), TEXT("GHFieldTargets"));
    Warmup = 0;
    if (bFightTest || bArcheryTest || Pack.IsActive() || bFieldTargets)
    {
        FirstSpecies = 0;
        Random.Initialize(426);
    }
    bool bTracing = bTrace;
#if !UE_BUILD_SHIPPING
    bTracing |= TraceNumber > 0;
#endif
    if (!CostRun.Configure(bPeaceful || bFightTest || bArcheryTest || Pack.IsActive() ||
        FieldHunt.TracksAssists() || bTracing)) return;
    if (CostRun.Count) AdvanceStep = &ThisClass::AdvanceCost;
#endif
    GetWorld()->GetTimerManager().SetTimer(Timer, this, AdvanceStep, float(StepSeconds), true);
}

void UGHWildlife::Stop(AActor* DestroyedScene)
{
    GetWorld()->GetTimerManager().ClearTimer(Timer);
    for (const auto& Walker : Herd)
    {
        if (auto* Beast = Walker.Beast.Get())
        {
            if (Walker.Permit) Beast->SetPhase(Phase::Return);
            Beast->WindupEnded.Unbind();
            Beast->DirectHit.Unbind();
            Beast->Defeated.Unbind();
            Beast->Destroy();
        }
    }
    Herd.Reset();
    Pack.Reset();
    FieldHunt.Stop();
#if WITH_DEV_AUTOMATION_TESTS
    PackTarget.Reset();
    if (CostRun.Count) CostRun.Reset(*GetWorld());
#endif
    Scene.Reset();
}

UGHWildlife::FWalker* UGHWildlife::FindWalker(const AGHWildBeast& Beast)
{
    const int32 Index = Beast.GetNumber() - 1;
    return Herd.IsValidIndex(Index) && Herd[Index].Beast.Get() == &Beast ? &Herd[Index] : nullptr;
}

bool UGHWildlife::Clear(const FVector& Point, const AGHWildBeast* Self, double Spacing) const
{
    for (const auto& Walker : Herd)
    {
        const auto* Other = Walker.Beast.Get();
        if (!Other || Other == Self) continue;
        if (Cost) ++Cost->Spacing;
        if (FVector::DistSquared(Point, Other->GetActorLocation()) < Spacing * Spacing) return false;
    }
    return true;
}

bool UGHWildlife::Place(FWalker& Walker, int32 Index, const APawn* Near)
{
    auto* Beast = Walker.Beast.Get();
    if (Beast && Beast->Health() > 0) return false;
    auto& World = *GetWorld();
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    if (!Game || Game->Catalogs().Quests().WildMonsterIds.IsEmpty()) return false;
    const auto Field = Game->Home().Terrain();
    if (!Field) return false;
    for (int32 Attempt = 0; Attempt < 32; ++Attempt)
    {
        // 新领地在全球采样，死亡复活只在原领地选点。
        FVector Up = Random.VRand();
        if (Beast)
            Up = (Walker.Home - HomeCenter + Up * (Attempt * 40.)).GetSafeNormal();
#if WITH_DEV_AUTOMATION_TESTS
        else if ((Walker.bInPack || bFieldTargets) && Near)
        {
            const double Offset = ((Attempt + 1) / 2) * (Attempt % 2 ? 11.25 : -11.25);
            const double Yaw = (Index == 0 ? -90. : 35.) + Offset;
            const FVector Forward = Near->GetActorForwardVector().RotateAngleAxis(Yaw, Near->GetActorUpVector());
            Up = (Near->GetActorLocation() - HomeCenter + Forward * 750.).GetSafeNormal();
        }
        else if (bArcheryTest && Near)
        {
            // 从角色前方向两侧寻找约 21 米外的可见落点，保留实际地表、遮挡和飞行时间。
            const double Yaw = ((Attempt + 1) / 2) * (Attempt % 2 ? 11.25 : -11.25);
            const FVector Forward = Near->GetActorForwardVector().RotateAngleAxis(Yaw, Near->GetActorUpVector());
            Up = (Near->GetActorLocation() - HomeCenter + Forward * 2150.).GetSafeNormal();
        }
        else if (bFightTest && Near)
            Up = (Near->GetActorLocation() - HomeCenter - Near->GetActorRightVector() * 700.).GetSafeNormal();
#endif
        FVector Point;
        const double Floor = Radius + Field->SurfaceHeight(Up) * 100.;
        if (!Ground(World, Up, (Field->OuterRadius() + 1.) * 100., Floor - 200., Point)) continue;
        // 只有自动化靶场显式指定相对站位。常规出生和复活都避开台地、通路与洞口。
        if (!Near && Field->IsReserved((Point - HomeCenter - Up * Height) / 100.)) continue;
        if (!Clear(Point, Beast, Beast ? 210. : 800.)) continue;
        if (World.OverlapBlockingTestByChannel(Point, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(WildClearance), FCollisionQueryParams(SCENE_QUERY_STAT(WildSpawn), true))) continue;
        FVector Heading = Random.VRand();
#if WITH_DEV_AUTOMATION_TESTS
        if (Walker.bInPack && Near)
        {
            const FVector Eye = Near->GetActorLocation() + Near->GetActorUpVector() * 50.;
            if (World.LineTraceTestByChannel(Eye, Point, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(PackHuntSpawn), true, Near))) continue;
            Heading = Near->GetActorLocation() - Point;
        }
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
            const auto& Species = Game->Catalogs().Quests().WildMonsterIds;
            const FTransform Transform(Facing, Point);
            Beast = World.SpawnActorDeferred<AGHWildBeast>(AGHWildBeast::StaticClass(), Transform);
            if (!Beast) return false;
            Beast->Number = uint8(Index + 1);
            Beast->DefinitionId = Species[(FirstSpecies + Index) % Species.Num()];
#if WITH_DEV_AUTOMATION_TESTS
            if (Walker.bInPack || bFieldTargets) Beast->DefinitionId = 6101;
#endif
            bool bWatchWindup = Walker.bInPack;
#if !UE_BUILD_SHIPPING
            bWatchWindup |= TraceNumber == Beast->GetNumber();
#endif
            if (bWatchWindup) Beast->WindupEnded.BindUObject(this, &ThisClass::OnWindupEnded);
            if (FieldHunt.TracksAssists()) Beast->DirectHit.BindUObject(this, &ThisClass::OnDirectHit);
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
        Walker.Encounter.Open(Beast->Encounter());
        Walker.ResetPursuit();
        Walker.FallSpeed = 0.;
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

// 按累计进度补齐本步。首个 AI 更新跨过整个硬直时也只移动一次。
bool UGHWildlife::AdvancePush(FWalker& Walker, double Now)
{
    auto& Beast = *Walker.Beast.Get();
    auto& Push = Beast.Push;
    if (!Beast.StaggerUntil || Push.Encounter != Beast.Encounter()) return false;
    const double T = FMath::Clamp((Now - Push.Started) / (Beast.StaggerUntil - Push.Started), 0., 1.);
    const double Goal = Push.Distance * T * (2. - T);
    const GH::AI::FTraversalContext Surface{*GetWorld(), Walker.Home,
        GH::Debug::Read(GetWorld(), EGHParam::WildLeash), WildClearance, Cost};
    while (Goal - Push.Moved > UE_KINDA_SMALL_NUMBER)
    {
        const FVector Up = (Beast.GetActorLocation() - HomeCenter).GetSafeNormal();
        const FVector Direction = FVector::VectorPlaneProject(Push.Direction, Up).GetSafeNormal();
        const double Length = FMath::Min(Push.Step, Goal - Push.Moved);
        const auto Step = ProbeMove(Surface, Beast, Direction, Length, GH::AI::ESurfaceUse::Push);
        const bool bMoved = Step && GH::AI::CommitStep(Beast, *Step);
        if (!IsValid(&Beast) || !Beast.StaggerUntil || Push.Encounter != Beast.Encounter()) return true;
        if (!bMoved)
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

void UGHWildlife::Walk(FWalker& Walker)
{
    auto& Beast = *Walker.Beast.Get();
    const FVector Up = Beast.GetActorUpVector();
    const double Angle = FMath::Clamp(Walker.Turn, -13., 13.);
    const FVector Forward = Beast.GetActorForwardVector().RotateAngleAxis(Angle, Up);
    Walker.Turn -= Angle;

    // 每步重新建立切平面，跨越极点时沿用上一步的前向。转大弯时先原地转身。
    const double Stride = FMath::Abs(Walker.Turn) > 30. ? 0. : Walker.Speed * StepSeconds;
    const GH::AI::FTraversalContext Surface{*GetWorld(), Walker.Home,
        GH::Debug::Read(GetWorld(), EGHParam::WildLeash), WildClearance, Cost};
    const auto Step = ProbeMove(Surface, Beast, Forward, Stride);
    const bool bMoved = Step && GH::AI::CommitStep(Beast, *Step);
    if (!IsValid(&Beast) || Beast.Phase() != Phase::Roam) return;
    if (bMoved)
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
    FStepContext Frame{Walker, Beast, Players, GetWorld()->GetTimeSeconds(), Cost ? &Cost->Sight : nullptr};
    Walker.SyncTarget();
    if (Beast.StaggerUntil) Walker.Navigation.Reset();
    if (Beast.bReconsiderTactic || Beast.StaggerUntil || (Walker.CommitUntil && Frame.Now >= Walker.CommitUntil))
    {
        Walker.ClearChoice();
        Beast.bReconsiderTactic = false;
    }
    if (AdvanceBody(Frame)) return;

    Frame.Leash = GH::Debug::Read(GetWorld(), EGHParam::WildLeash);
    Frame.BiteRange = GH::Debug::Read(GetWorld(), EGHParam::WildBite);
    if (Beast.Phase() != Phase::Roam && Beast.Phase() != Phase::Return)
    {
        if (!KeepTarget(Frame)) return;
        if (Beast.StaggerUntil)
        {
            if (AdvancePush(Walker, Frame.Now))
            {
                TraceEvent(Beast, TEXT("Wait"), TEXT("Stagger"), TEXT("Blocked"));
                return;
            }
            // 最后一段击退可能跨过领地或回巢边界，后续攻击与战术必须使用落点重新判断。
            Frame.SetPosition(Beast.GetActorLocation());
            if (!KeepTarget(Frame)) return;
        }
        if (AdvanceAttack(Frame)) return;
    }

    Observe(Frame);
    GH::AI::FWildIntent Intent;
    {
        FWildCostTimer Decision(Cost, &FWildCostStep::Decision);
        const auto& In = Frame.Observation;
        TOptional<EGHWildChoice> Choice;
        // 贴身自卫、无可用追踪点及越界等待仍执行原规则，不参与战术选择。
        if (In.Phase == Phase::Chase && !In.bCanStartBite && In.bCanPursue && In.PursuitPoint)
        {
            Choice = SelectTactic(Frame);
            if (!Choice)
            {
                Walker.Navigation.Reset();
                TraceEvent(Beast, TEXT("SelectTactic"), TEXT("NoChoice"), TEXT("Blocked"));
                return;
            }
        }
        Intent = GH::AI::DecideWild(In, Choice);
        if (Walker.bInPack && Intent.Op == EWildOp::Approach)
        {
            // 战术和起招资格仍由个体决定。分工只替换这一步的移动目的地，不污染最后目击位置。
            const auto* Order = Pack.OrderFor(Beast);
            if (Order && Frame.InTerritory(Order->GoalCm) &&
                FVector::DistSquared(Frame.Here, Order->GoalCm) > FMath::Square(GH::AI::WildLookAhead))
            {
                Intent.Point = Order->GoalCm;
                Intent.Goal = GH::AI::EWildGoal::Point;
            }
        }
    }
    const EStep Result = ExecuteWild(Frame, Intent);
    if (Cost && Result == EStep::Blocked)
    {
        ++Cost->Blocked;
        if (Intent.Op == EWildOp::Approach) ++Cost->ChaseBlocked;
    }
#if !UE_BUILD_SHIPPING
    if (TraceNumber > 0 && IsValid(&Beast) && Beast.GetNumber() == TraceNumber) TraceDecision(Intent, Result, Frame);
#endif
    if (Result == EStep::Stale)
    {
        // 路线因世界变化失效时，不提前解除原有战术承诺。
        if (Frame.NavEvent.Reject == EPathReject::None)
        {
            Walker.ClearChoice();
            Walker.Navigation.Reset();
        }
    }
    else if (Intent.Op == EWildOp::Approach || Intent.Op == EWildOp::Hold)
        ResolvePursuit(Frame, Intent.Op, Result);
}

// 倒地和失足独占本步，不允许同一步落地再咬人。
bool UGHWildlife::AdvanceBody(FStepContext& Frame)
{
    auto& Beast = Frame.Beast;
    auto& Walker = Frame.Walker;
    const double Now = Frame.Now;
    const double Age = Now - Beast.PhaseStart;
    if (Beast.Phase() == Phase::Down)
    {
        TraceEvent(Beast, TEXT("Wait"), TEXT("Down"), TEXT("Blocked"));
        Walker.ResetPursuit();
        if (Age >= Beast.PhaseDuration && Beast.Encounter() < MAX_int32 &&
            Now >= Walker.RetryAt && !Place(Walker, Beast.GetNumber() - 1, nullptr))
            Walker.RetryAt = Now + 1.;
        return true;
    }

    // 脚下有向上的地表就能站定战斗。出生和迈步仍使用原来的坡度限制。
    const FVector Start = Beast.GetActorLocation();
    const double Floor = FVector::Distance(HomeCenter, Start) - Height;
    FVector Here;
    const FVector Up = (Start - HomeCenter).GetSafeNormal();
    const double Support = GH::AI::MaxStepHeight;
    if (!Ground(*GetWorld(), Up, Floor + Support, Floor - Support, Here, UE_KINDA_SMALL_NUMBER))
    {
        // 真正失去支撑时取消本轮扑咬，落地后再重新索敌和预警。
        TraceEvent(Beast, TEXT("Fall"), TEXT("LostSupport"), TEXT("Interrupted"));
        Walker.ResetPursuit();
        if (Beast.Phase() != Phase::Return) Beast.SetPhase(Phase::Return);
        // 只沿当地重力向下找第一层地面。陡壁、坑底和无法行走的位置都不能触发换点。
        FHitResult Below;
        if (Floor > 0. && GetWorld()->LineTraceSingleByObjectType(Below, HomeCenter + Up * (Floor + Support), HomeCenter,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(WildFall), true)))
        {
            const double Gap = Below.Distance - Support;
            if (!Below.bStartPenetrating && Gap > .1)
            {
                const double Gravity = FMath::Abs(GetWorld()->GetGravityZ());
                const double Drop = (Walker.FallSpeed + .5 * Gravity * StepSeconds) * StepSeconds;
                Walker.FallSpeed = Drop >= Gap ? 0. : Walker.FallSpeed + Gravity * StepSeconds;
                Beast.SetActorLocation(Start - Up * FMath::Min(Gap, Drop));
                return true;
            }
        }
        Walker.FallSpeed = 0.;
        return true;
    }
    Walker.FallSpeed = 0.;
    if (!Here.Equals(Start, .1)) Beast.SetActorLocation(Here);
    // 小于防抖阈值时不会修正实体，判达和探步都从实体的实际位置开始。
    Frame.SetPosition(Beast.GetActorLocation());
    return false;
}

TOptional<EGHWildChoice> UGHWildlife::SelectTactic(FStepContext& Frame)
{
    auto& Walker = Frame.Walker;
    if (Walker.Choice) return Walker.Choice;

    auto& Beast = Frame.Beast;
    const auto* Species = Beast.Definition();
    if (!Species || Beast.HealthLimit() <= 0)
    {
        UE_LOG(LogTemp, Error, TEXT("野兽无法选择战术，物种或生命上限无效 id=%d"), Beast.GetNumber());
        return {};
    }

    // 仅在谨慎型的选择点探测回巢第一步。复用实际坡度、障碍与间距判断，不试移实体。
    const bool bCautious = Species->Brain == EGHMonsterBrain::CautiousHunter;
    bool bCanWithdraw = false;
    if (bCautious && !GH::AI::AtHome(Frame.FromHome))
    {
        bCanWithdraw = ChooseDirectStep(Frame, {GH::AI::EWildGoal::Home, Walker.Home},
            GH::Debug::Read(GetWorld(), EGHParam::WildReturn) * StepSeconds).IsSet();
    }
    const float Health01 = FMath::Clamp(float(Beast.Health()) / Beast.HealthLimit(), 0.f, 1.f);
    Walker.Choice = Beast.ChooseTactic({Species->Brain, Health01, Frame.Observation.bCanPursue, bCanWithdraw});
    if (!Walker.Choice)
    {
        UE_LOG(LogTemp, Error, TEXT("野兽本步没有可执行战术 id=%d encounter=%d brain=%d"),
            Beast.GetNumber(), Beast.Encounter(), int32(Species->Brain));
        return {};
    }
    Walker.CommitUntil = bCautious ? Frame.Now + CautiousCommitSeconds : 0.;
    return Walker.Choice;
}

void UGHWildlife::TraceEvent(const AGHWildBeast& Beast, const TCHAR* Op, const TCHAR* Reason, const TCHAR* Result)
{
#if !UE_BUILD_SHIPPING
    if (TraceNumber <= 0 || Beast.GetNumber() != TraceNumber) return;
    WriteTrace(FString::Printf(
        TEXT("Wild decision number=%d encounter=%d phase=%s target=%s targetLife=%d reason=%s op=%s result=%s"),
        TraceNumber, Beast.Encounter(), *StaticEnum<EGHWildPhase>()->GetNameStringByValue(int64(Beast.Phase())),
        *GetNameSafe(Beast.Target()), Beast.TargetLife(), Reason, Op, Result));
#endif
}

#if !UE_BUILD_SHIPPING
// 专服启动参数 -GHTraceWildDecision=1 只跟踪编号 1，连续相同的决定只输出一次。
void UGHWildlife::TraceDecision(const GH::AI::FWildIntent& Intent, EStep Result, const FStepContext& Frame)
{
    static constexpr const TCHAR* Ops[] = {
        TEXT("Walk"), TEXT("Acquire"), TEXT("Approach"), TEXT("Hold"), TEXT("Warn"), TEXT("Return"),
        TEXT("GoHome"), TEXT("ResumeRoam")};
    static constexpr const TCHAR* Reasons[] = {
        TEXT("Patrol"), TEXT("Sighted"), TEXT("Tracking"), TEXT("InReach"), TEXT("LostSight"), TEXT("Leash"),
        TEXT("Home"), TEXT("Committed"), TEXT("Withdraw")};
    static constexpr const TCHAR* Results[] = {TEXT("Applied"), TEXT("Blocked"), TEXT("Stale"), TEXT("Arrived")};
    static constexpr const TCHAR* Paths[] = {TEXT("Found"), TEXT("NoPath"), TEXT("BudgetExceeded"), TEXT("Stale")};
    static constexpr const TCHAR* Refusals[] = {TEXT("None"), TEXT("Scene"), TEXT("Terrain"), TEXT("Building"),
        TEXT("Beast"), TEXT("Encounter"), TEXT("Request"), TEXT("Target"), TEXT("Goal"), TEXT("Blocked")};
    const auto& Task = Frame.Walker.Navigation.Task;
    const auto& Event = Frame.NavEvent;
    const auto& Stamp = Event.Stamp.RequestId || !Task ? Event.Stamp : Task->Stamp;
    const TCHAR* PathState = !Task ? TEXT("Idle") : Task->State.IsType<GH::AI::FQueued>() ? TEXT("Queued") :
        Task->State.IsType<GH::AI::FBackoff>() ? TEXT("Backoff") :
        Task->State.IsType<GH::AI::FFollowing>() ? TEXT("Following") : TEXT("Direct");
    FString Line = FString::Printf(
        TEXT("Wild decision number=%d encounter=%d phase=%s target=%s targetLife=%d reason=%s op=%s result=%s ")
        TEXT("path=%s query=%s request=%llu terrain=%d building=%d reject=%s"),
        TraceNumber, Intent.Encounter, *StaticEnum<EGHWildPhase>()->GetNameStringByValue(int64(Intent.From)),
        *GetNameSafe(Intent.Target.Pawn.Get()), Intent.Target.Life, Reasons[uint8(Intent.Reason)],
        Ops[uint8(Intent.Op)], Results[uint8(Result)], PathState,
        Event.QueryStatus ? Paths[uint8(*Event.QueryStatus)] : TEXT("None"),
        Stamp.RequestId, Stamp.TerrainRevision, Stamp.BuildingRevision, Refusals[uint8(Event.Reject)]);
    WriteTrace(MoveTemp(Line));
}

void UGHWildlife::WriteTrace(FString Line)
{
    if (Line == LastDecision) return;
    UE_LOG(LogTemp, Display, TEXT("%s"), *Line);
    LastDecision = MoveTemp(Line);
}
#endif

TArray<AGHPlanetCharacter*, TInlineAllocator<8>> UGHWildlife::LivingPlayers() const
{
    TArray<AGHPlanetCharacter*, TInlineAllocator<8>> Players;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        auto* Controller = It->Get();
        auto* Player = Controller ? Controller->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (Player && Player->Health() > 0) Players.Add(Player);
    }
    return Players;
}

void UGHWildlife::Advance()
{
    if (!Scene.IsValid() || !Scene->IsReady()) return;
    // 这一批野兽的索敌和反击共用更新后的遮挡。
    if (GH::Combat::PrepareSight(*GetWorld()) && (!Scene.IsValid() || !Scene->IsReady())) return;
    const double Now = GetWorld()->GetTimeSeconds();
    auto Players = LivingPlayers();
#if WITH_DEV_AUTOMATION_TESTS
    // 两个独立场景均显式放出两只同种狼。委托场景由专服用例驱动真实命中，保持靶位固定。
    if (Pack.IsActive() || bFieldTargets)
    {
        if (Herd.IsEmpty())
        {
            if (Players.Num() != 2 || !Players[0]->GetPlayerState() || !Players[1]->GetPlayerState()) return;
            if (Pack.IsActive() && ++Warmup < 120) return;
            PackTarget = Players[Players[0]->GetPlayerState()->GetPlayerId() <
                Players[1]->GetPlayerState()->GetPlayerId() ? 0 : 1];
            Herd.SetNum(2);
            if (Pack.IsActive()) Herd[0].bInPack = Herd[1].bInPack = true;
        }
        for (int32 I = 0; I < Herd.Num(); ++I)
            if (!Herd[I].Beast.IsValid() && !Place(Herd[I], I, PackTarget.Get())) return;
        if (bFieldTargets)
        {
            for (auto& Walker : Herd)
                FieldHunt.Prune(Walker.Encounter, Walker.Beast.Get(), Now);
            return;
        }
        Players.RemoveAll([&](const AGHPlanetCharacter* Player) { return Player != PackTarget.Get(); });
    }
#endif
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
        Herd.SetNum(Random.RandRange(int32(GH::Debug::Read(GetWorld(), EGHParam::WildMin)),
            int32(GH::Debug::Read(GetWorld(), EGHParam::WildMax))));
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven wildlife target=%d"), Herd.Num());
    }

    const int32 FirstWaiting = BeginRouteBudget();
    if (Pack.IsActive()) CoordinatePack(Now);
    TConstArrayView<AGHPlanetCharacter*> Candidates = Players;
    for (int32 I = 0; I < Herd.Num(); ++I)
    {
        auto& Walker = Herd[I];
        if (FieldHunt.TracksAssists()) FieldHunt.Prune(Walker.Encounter, Walker.Beast.Get(), Now);
        if (I == FirstWaiting) RemainingRouteNodes = MaxRouteNodes;
        const APawn* Near = nullptr;
#if WITH_DEV_AUTOMATION_TESTS
        // 旧的营地回归隔离野怪索敌，实战用例只让第一只响应，保持伤害来源确定。
        if (bPeaceful || (bFightTest && I > 0)) Candidates = {};
        if (bFightTest && I == 0 && !Players.IsEmpty()) Near = Players[0];
#endif
        if (Walker.Beast.IsValid()) Simulate(Walker, Candidates);
        else if (!Place(Walker, I, Near)) continue;
        if (bTrace)
        {
            const auto& Beast = *Walker.Beast.Get();
            const FVector P = Beast.GetActorLocation();
            UE_LOG(LogTemp, Display, TEXT("Wildlife pose id=%d xyz=%.1f,%.1f,%.1f"), Beast.GetNumber(), P.X, P.Y, P.Z);
        }
    }
}
