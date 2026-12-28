#include "Planet/GHWildlife.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    using GH::Planet::HomeCenter;
    using GH::AI::EPathReject;
    using GH::AI::EPathStatus;
    using GH::AI::EStep;
    using GH::AI::EWildGoal;
    using GH::AI::FBackoff;
    using GH::AI::FDirect;
    using GH::AI::FFollowing;
    using GH::AI::FWaitingArea;
    using GH::AI::FNavTask;
    using GH::AI::FSurfaceGoal;
    using GH::AI::FSurfaceStep;
    using GH::AI::FTraversalContext;
}

TOptional<FSurfaceStep> UGHWildlife::ProbeMove(const FTraversalContext& Surface,
    const AGHWildBeast& Beast, const FVector& Forward, double TravelCm, GH::AI::ESurfaceUse Use) const
{
    return GH::AI::ProbeStep(Surface, Beast, Forward, TravelCm, Use,
        [&](const FVector& End) { return Clear(End, &Beast, 210.); });
}

TOptional<FSurfaceGoal> UGHWildlife::FStepContext::MakeGoal(const GH::AI::FWildIntent& Intent) const
{
    if (Intent.Goal == EWildGoal::Home)
    {
        if (Intent.Op != GH::AI::EWildOp::GoHome) return {};
        return FSurfaceGoal{EWildGoal::Home, Walker.Home};
    }
    if (Intent.Op != GH::AI::EWildOp::Approach || !Intent.Point || Intent.Point->ContainsNaN()) return {};
    if (Intent.Goal == EWildGoal::Point) return FSurfaceGoal{EWildGoal::Point, *Intent.Point};

    const auto* Target = Intent.Target.Pawn.Get();
    if (Intent.Goal != EWildGoal::Bite || !Observation.bVisible || !Target ||
        !Target->GetActorLocation().Equals(*Intent.Point) ||
        !FMath::IsFinite(BiteRange) || BiteRange <= 0.) return {};
    return FSurfaceGoal{EWildGoal::Bite, *Intent.Point, BiteRange};
}

TOptional<UGHWildlife::FDirectChoice> UGHWildlife::ChooseDirectStep(const FStepContext& Frame,
    const FSurfaceGoal& Goal, double StrideCm) const
{
    const auto& Beast = Frame.Beast;
    const FVector Up = (Frame.Here - HomeCenter).GetSafeNormal();
    if (Up.Dot(Goal.CenterCm - HomeCenter) <= 0.) return {};
    const FVector Forward = FVector::VectorPlaneProject(Goal.CenterCm - Frame.Here, Up).GetSafeNormal();
    const FTraversalContext Surface{*GetWorld(), Frame.Walker.Home, Frame.Leash, GH::AI::WildClearance, Cost};

    // 优先到达，再取首个显著推进的普通步，最后才考虑微小推进。
    const double StartDistance = FVector::Dist(Frame.Here, Goal.CenterCm);
    TOptional<FDirectChoice> Best;
    const auto Consider = [&](const FSurfaceStep& Step, bool bOrdinary)
    {
        if (Goal.Reached(Step.EndCm, Beast, Cost))
        {
            Best = FDirectChoice{Step, true};
            return true;
        }
        if (!bOrdinary || (Best && Best->bStrong)) return false;
        const double Gain = StartDistance - FVector::Dist(Step.EndCm, Goal.CenterCm);
        const bool bStrong = Gain >= .3 * Step.TravelCm;
        if (Gain > UE_KINDA_SMALL_NUMBER && (!Best || bStrong)) Best = FDirectChoice{Step, bStrong};
        return false;
    };

    bool bTriedForward = false;
    const bool bFinished = Goal.ForEachFinish(Frame.Here, StrideCm, [&](const FVector& Direction, double Length)
    {
        const bool bStraight = Goal.Type == EWildGoal::Point || (Length == StrideCm && Direction.Equals(Forward));
        bTriedForward |= bStraight;
        const auto Step = ProbeMove(Surface, Beast, Direction, Length);
        // 仅复用正向普通步。走满 Point 末段仍未命中，可能落在不同地层。
        return Step && Consider(*Step, bStraight && (Goal.Type != EWildGoal::Point || Step->TravelCm < Length));
    });
    if (bFinished || Forward.IsNearlyZero()) return Best;

    bool bNear = bTriedForward;
    if (Goal.Type == EWildGoal::Point)
    {
        const auto Delta = GH::AI::SurfaceDelta(Frame.Here, (Goal.CenterCm - HomeCenter).GetSafeNormal());
        if (!Delta) return {};
        // 精确末段略长于步长时，普通步仍可能落在 1 cm 容差内。
        const double Distance = Delta->Size();
        bNear = Distance <= StrideCm + FSurfaceGoal::PointTolerance;
        StrideCm = FMath::Min(StrideCm, Distance);
    }
    for (double Angle : {0., 40., -40., 75., -75.})
    {
        if (Angle == 0. && bTriedForward) continue;
        const auto Step = ProbeMove(Surface, Beast, Forward.RotateAngleAxis(Angle, Up), StrideCm);
        if (Step && Consider(*Step, true)) break;
        if (!bNear && Best && Best->bStrong) break;
    }
    return Best;
}

int32 UGHWildlife::BeginRouteBudget()
{
    int32 First = INDEX_NONE;
    double Earliest = 0.;
    for (int32 I = 0; I < Herd.Num(); ++I)
    {
        const auto& Walker = Herd[I];
        const auto* Queued = Walker.Navigation.Waiting();
        const auto* Beast = Walker.Beast.Get();
        if (!Queued || !Beast || Beast->bNewTarget) continue;
        const auto& Task = *Walker.Navigation.Task;
        const bool bChasing = Task.Anchor.Type != EWildGoal::Home;
        if (Task.Stamp.Scene != Scene || Task.Stamp.Beast != Walker.Beast ||
            Task.Stamp.Target.IsSet() != bChasing ||
            GH::AI::CheckPathOwner(Task.Stamp, GetWorld()) != EPathReject::None) continue;
        if (First == INDEX_NONE || Queued->Since < Earliest)
        {
            First = I;
            Earliest = Queued->Since;
        }
    }
    // 只预留首个搜索机会，保持种群模拟顺序和随机流不变。
    RemainingRouteNodes = First == INDEX_NONE ? MaxRouteNodes : 0;
    return First;
}

EPathReject UGHWildlife::CheckRoute(const FStepContext& Frame, const FSurfaceGoal& Goal) const
{
    const auto& Walker = Frame.Walker;
    const auto& Nav = Walker.Navigation;
    const auto& Task = *Nav.Task;
    if (Task.Stamp.RequestId != Nav.LastRequestId) return EPathReject::Request;
    if (Task.Stamp.Scene != Scene) return EPathReject::Scene;
    if (Task.Stamp.Beast != Walker.Beast || Frame.Beast.GetWorld() != GetWorld()) return EPathReject::Beast;
    const double Tolerance = Goal.Type == EWildGoal::Point ? FSurfaceGoal::PointTolerance : 120.;
    if (!Task.MatchesGoal(Goal, Walker.Home, Frame.Leash) ||
        FVector::DistSquared(Goal.CenterCm, Task.Anchor.CenterCm) > FMath::Square(Tolerance))
        return EPathReject::Goal;
    return GH::AI::CheckPathStamp(Task.Stamp);
}

EStep UGHWildlife::CommitMove(FStepContext& Frame, const FSurfaceStep& Step, const FSurfaceGoal& Goal)
{
    auto& Nav = Frame.Walker.Navigation;
    auto& Beast = Frame.Beast;
    const auto Stamp = Nav.Task->Stamp;
    const bool bMoved = GH::AI::CommitStep(Beast, Step);
    // 移动可能同步触发受击。旧动作不能推进新目标的路线或改写它的追击进度。
    if (!Nav.Task || Nav.Task->Stamp != Stamp)
    {
        Frame.NavEvent.Reject = EPathReject::Request;
        return EStep::Stale;
    }
    if (GH::AI::CheckPathOwner(Stamp, GetWorld()) != EPathReject::None || Beast.bNewTarget)
    {
        Nav.Reset();
        return EStep::Stale;
    }
    if (!bMoved) return EStep::Blocked;
    if (!Goal.Reached(Beast.GetActorLocation(), Beast, Cost)) return EStep::Applied;
    Nav.Reset();
    return EStep::Arrived;
}

EStep UGHWildlife::FollowRoute(FStepContext& Frame, FSurfaceGoal Goal, double StrideCm, bool bJustPlanned)
{
    auto& Walker = Frame.Walker;
    auto& Nav = Walker.Navigation;
    auto& Task = *Nav.Task;
    Frame.NavEvent.Stamp = Task.Stamp;
    const FTraversalContext Surface{*GetWorld(), Walker.Home, Frame.Leash, GH::AI::WildClearance, Cost};
    auto Reject = CheckRoute(Frame, Goal);
    if (Reject == EPathReject::None && Goal.Type == EWildGoal::Point)
    {
        if (!Scene->EnsureArea(Goal.ProjectionBounds(), 0.)) return EStep::Pending;
        if (!Goal.ProjectPoint(Surface)) Reject = EPathReject::Goal;
    }
    if (Reject != EPathReject::None)
    {
        if (Cost) ++Cost->Invalidated;
        Frame.NavEvent.Reject = Reject;
        Nav.Reset();
        return EStep::Stale;
    }

    // 复用路点只表示仍可沿原方向行走。到达与否始终使用本步目标和当前视线。
    auto& Route = Task.State.Get<FFollowing>();
    if (Goal.Reached(Frame.Here, Frame.Beast, Cost))
    {
        Nav.Reset();
        return EStep::Arrived;
    }
    const auto Blocked = [&]
    {
        Frame.NavEvent.Reject = EPathReject::Blocked;
        if (bJustPlanned) Task.Backoff(Frame.Now);
        else Task.Direct(1);
        return EStep::Blocked;
    };
    while (Route.PointsCm.IsValidIndex(Route.Next) &&
        Frame.Here.Equals(Route.PointsCm[Route.Next], UE_KINDA_SMALL_NUMBER)) ++Route.Next;
    if (!Route.PointsCm.IsValidIndex(Route.Next)) return Blocked();

    const FVector Point = Route.PointsCm[Route.Next];
    const auto Delta = GH::AI::SurfaceDelta(Frame.Here, (Point - HomeCenter).GetSafeNormal());
    if (!Delta || Delta->IsNearlyZero()) return Blocked();
    const double Distance = Delta->Size();
    const auto Step = ProbeMove(Surface, Frame.Beast, *Delta / Distance, FMath::Min(StrideCm, Distance));
    if (!Step) return Blocked();
    const bool bEnd = Step->TravelCm >= Distance;
    if (bEnd)
    {
        const bool bLast = Route.Next + 1 == Route.PointsCm.Num();
        if (bLast ? !Goal.Reached(Step->EndCm, Frame.Beast, Cost) : !Step->EndCm.Equals(Point, 1.))
            return Blocked();
    }

    const auto Result = CommitMove(Frame, *Step, Goal);
    if (Result == EStep::Blocked) return Blocked();
    if (Result == EStep::Applied && bEnd) ++Route.Next;
    return Result;
}

EStep UGHWildlife::RequestRoute(FStepContext& Frame, const FSurfaceGoal& Goal, double StrideCm)
{
    auto& Nav = Frame.Walker.Navigation;
    auto& Task = *Nav.Task;
    if (Nav.LastRequestId == MAX_uint64) return EStep::Blocked;
    const int32 Minimum = Nav.Waiting() ? MaxRouteNodes : GH::AI::FPathQuery::DefaultNodes;
    if (RemainingRouteNodes < Minimum)
    {
        Task.Queue(Frame.Now);
        return EStep::Blocked;
    }

    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game || !Scene.IsValid() || !Scene->IsReady() || !Game->Structures().IsReady()) return EStep::Blocked;
    Task.Stamp.Scene = Scene;
    Task.Stamp.TerrainRevision = Game->Home().Revision();
    Task.Stamp.BuildingRevision = Game->Structures().Revision();
    Task.Stamp.RequestId = ++Nav.LastRequestId;
    Task.Anchor = Goal;
    GH::AI::FPathQuery Query{Task.Stamp, Goal, Frame.Here, Task.HomeCm, Frame.Leash};
    Query.NodeBudget = RemainingRouteNodes;
    auto Result = GH::AI::FindRoute(Query, Cost);
    RemainingRouteNodes -= Result.Expanded;
    if (Cost && Goal.Type != EWildGoal::Home) ++Cost->ChaseRequests;
    Frame.NavEvent = {Result.Stamp, Result.Status, Result.Reject};
    if (!Nav.Task || Nav.Task->Stamp != Result.Stamp)
    {
        Frame.NavEvent.Reject = EPathReject::Request;
        return EStep::Stale;
    }
    if (Result.Status == EPathStatus::Pending)
    {
        Task.State.Set<FWaitingArea>({Result.PendingArea});
        return EStep::Pending;
    }
    if (Result.Status == EPathStatus::Stale)
    {
        Nav.Reset();
        return EStep::Stale;
    }
    if (Result.Status == EPathStatus::Found)
    {
        Task.State.Set<FFollowing>({MoveTemp(Result.PointsCm)});
        return FollowRoute(Frame, Goal, StrideCm, true);
    }
    // 小额度截断后只排队一次，轮到时按最新目标重算。完整额度也耗尽才退避。
    if (Result.Status == EPathStatus::BudgetExceeded && Query.NodeBudget < MaxRouteNodes)
        Task.Queue(Frame.Now);
    else Task.Backoff(Frame.Now);
    return EStep::Blocked;
}

EStep UGHWildlife::Navigate(FStepContext& Frame, const GH::AI::FWildIntent& Intent, double StrideCm)
{
    auto& Walker = Frame.Walker;
    auto& Nav = Walker.Navigation;
    const auto Goal = Frame.MakeGoal(Intent);
    if (!Goal || !FMath::IsFinite(StrideCm) || StrideCm <= 0.) return EStep::Stale;
    if (Nav.Task && Nav.Task->State.IsType<FFollowing>()) return FollowRoute(Frame, *Goal, StrideCm);

    TOptional<GH::AI::FPlayerRef> Target;
    if (Goal->Type != EWildGoal::Home) Target = Intent.Target;
    // 排队期间只绑定任务身份。目标轻微移动不改变排队时间，也不会重置受阻计数。
    if (!Nav.Task || Nav.Task->Stamp.Scene != Scene || Nav.Task->Stamp.Beast != Walker.Beast ||
        Nav.Task->Stamp.Encounter != Frame.Beast.Encounter() || Nav.Task->Stamp.Target != Target ||
        !Nav.Task->MatchesGoal(*Goal, Walker.Home, Frame.Leash))
    {
        const GH::AI::FPathStamp Stamp{Scene, 0, 0, Walker.Beast, Frame.Beast.Encounter(), 0, Target};
        Nav.Task.Emplace(FNavTask{Stamp, *Goal, Walker.Home, Frame.Leash});
    }

    auto& Task = *Nav.Task;
    if (const auto* Waiting = Task.State.TryGet<FWaitingArea>())
    {
        // 缺块不累计受阻步数，也不占下一步的排队预算。目标或修订变化后直接重新判断。
        if (CheckRoute(Frame, *Goal) == EPathReject::None && !Scene->EnsureArea(Waiting->Bounds, 0.))
            return EStep::Pending;
        Task.Direct(FNavTask::StallLimit);
    }
    // 追踪远处记忆点仅用其径向，临近时再查询真实站位。原始坐标留给新请求。
    FSurfaceGoal Current = *Goal;
    bool bCanStep = true;
    if (Current.Type == EWildGoal::Point)
    {
        const auto Delta = GH::AI::SurfaceDelta(Frame.Here, (Current.CenterCm - HomeCenter).GetSafeNormal());
        bCanStep = Delta.IsSet();
        if (Delta && Delta->Size() <= StrideCm + FSurfaceGoal::PointTolerance)
        {
            if (!Scene->EnsureArea(Current.ProjectionBounds(), 0.)) return EStep::Pending;
            bCanStep = Current.ProjectPoint({*GetWorld(), Walker.Home, Frame.Leash, GH::AI::WildClearance, Cost});
        }
    }
    if (bCanStep && Current.Reached(Frame.Here, Frame.Beast, Cost))
    {
        Nav.Reset();
        return EStep::Arrived;
    }
    const auto Choice = bCanStep ? ChooseDirectStep(Frame, Current, StrideCm) : TOptional<FDirectChoice>{};
    const bool bCanTakeSmallStep = Task.CanTakeSmallStep();
    if (bCanTakeSmallStep || (Choice && Choice->bStrong))
    {
        const EStep Result = Choice ? CommitMove(Frame, Choice->Step, Current) : EStep::Blocked;
        if (Result != EStep::Applied && Result != EStep::Blocked) return Result;
        if (Result == EStep::Applied && Choice->bStrong) Task.Direct();
        else if (bCanTakeSmallStep) ++Task.State.Get<FDirect>().StalledSteps;
        return Result;
    }
    if (const auto* Retry = Task.State.TryGet<FBackoff>(); Retry && Frame.Now < Retry->RetryAt &&
        GH::AI::CheckPathStamp(Task.Stamp) == EPathReject::None)
        return EStep::Blocked;
    return RequestRoute(Frame, *Goal, StrideCm);
}
