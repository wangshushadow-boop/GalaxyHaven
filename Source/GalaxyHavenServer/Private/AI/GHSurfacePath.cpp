#include "AI/GHSurfacePath.h"
#include "AI/GHWildCost.h"
#include "Algo/Reverse.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GraphAStar.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::AI
{
    EPathReject CheckPathOwner(const FPathStamp& Stamp, const UWorld* World)
    {
        const auto* Beast = Stamp.Beast.Get();
        if (!World || !Beast || Beast->GetWorld() != World || !Beast->HasAuthority() || Beast->StaggerEnd())
            return EPathReject::Beast;
        if (Beast->Encounter() != Stamp.Encounter || Beast->Health() <= 0) return EPathReject::Encounter;
        if (Stamp.Target)
        {
            const auto* Player = Stamp.Target->Pawn.Get();
            if (Beast->Phase() != EGHWildPhase::Chase || !Player || Beast->Target() != Player ||
                Player->GetWorld() != World || !Player->IsPlayerControlled() || Player->Health() <= 0 ||
                Beast->TargetLife() != Stamp.Target->Life || Player->Actions().Life() != Stamp.Target->Life)
                return EPathReject::Target;
        }
        else if (Beast->Phase() != EGHWildPhase::Return) return EPathReject::Target;
        return EPathReject::None;
    }

    EPathReject CheckPathStamp(const FPathStamp& Stamp)
    {
        auto* Scene = Stamp.Scene.Get();
        if (!Scene || !Scene->IsReady()) return EPathReject::Scene;
        auto* World = Scene->GetWorld();
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!Game || Game->Planet().Scene() != Scene) return EPathReject::Scene;
        if (Game->Planet().Revision() != Stamp.TerrainRevision) return EPathReject::Terrain;
        if (!Game->Planet().Structures().IsReady() || Game->Planet().Structures().Revision() != Stamp.BuildingRevision)
            return EPathReject::Building;
        if (!Stamp.RequestId) return EPathReject::Request;
        return CheckPathOwner(Stamp, World);
    }

    namespace
    {
        constexpr double CellCm = 60.;
        constexpr double MaxEdgeCm = 96.;
        constexpr int32 StartRef = 0, GoalRef = 1;

        bool PrepareArea(const FBox& Bounds, FPathResult& Result)
        {
            if (Result.Stamp.Scene->EnsureArea(Bounds, 0.)) return true;
            Result.Status = EPathStatus::Pending;
            Result.PendingArea = Bounds;
            return false;
        }

        struct FSurfaceGraph
        {
            using FNodeRef = int32;
            struct FNode { FIntPoint Cell; FVector Point; };
            struct FEdge { int32 To; double Length; };

            FVector Forward, Right;
            double RangeCm;
            TMap<FIntPoint, int32> Cells;
            TArray<FNode> Nodes;
            TArray<FEdge, TInlineAllocator<8>> Edges;

            FSurfaceGraph(const FVector& Start, const FSurfaceGoal& Goal, const FVector& Up) : RangeCm(Goal.Range())
            {
                Forward = FVector::VectorPlaneProject(Goal.CenterCm - Start, Up).GetSafeNormal();
                if (Forward.IsNearlyZero()) Up.FindBestAxisVectors(Forward, Right);
                else Right = FVector::CrossProduct(Up, Forward);
                Nodes.Add({FIntPoint::ZeroValue, Start});
                // 目标中心只供 UE 计算启发值，不加入邻边。范围内有遮挡时仍需继续搜索。
                Nodes.Add({FIntPoint::ZeroValue, Goal.CenterCm});
                Cells.Add(FIntPoint::ZeroValue, StartRef);
            }

            bool IsValidRef(int32 Ref) const { return Nodes.IsValidIndex(Ref); }
            double GetHeuristicScale() const { return 1.; }
            double GetHeuristicCost(int32 From, int32 To) const
            {
                return FMath::Max(0., FVector::Dist(Nodes[From].Point, Nodes[To].Point) - RangeCm);
            }
            bool ShouldIgnoreClosedNodes() const { return true; }
            bool IsTraversalAllowed(int32, int32) const { return true; } // 只生成已经通过地表检查的边
            int32 GetNeighbourCount(int32) const { return Edges.Num(); }
            int32 GetNeighbour(int32, int32 Index) const { return Edges[Index].To; }
            double GetTraversalCost(int32, int32 To) const
            {
                return Edges.FindByPredicate([To](const FEdge& Edge){ return Edge.To == To; })->Length;
            }

            // 格子按起点切面编号。每条边从当前落点重新计算切向距离，沿真实地表计费。
            void PrepareEdges(const FTraversalContext& Context, int32 Ref, FGraphAStar<FSurfaceGraph>::FNodePool& Pool)
            {
                static const FIntPoint Directions[] = {{1,0}, {1,1}, {1,-1}, {0,1}, {0,-1}, {-1,1}, {-1,-1}, {-1,0}};
                Edges.Reset();
                const FNode From = Nodes[Ref]; // 添加邻点时 Nodes 可能扩容
                const FVector Origin = Nodes[StartRef].Point;
                for (const auto Offset : Directions)
                {
                    const FIntPoint Cell = From.Cell + Offset;
                    const int32* Known = Cells.Find(Cell);
                    if (Known)
                    {
                        const auto* Node = Pool.Find(*Known);
                        if (Node && Node->IsClosed()) continue;
                    }
                    const FVector Target = Origin + (Forward * Cell.X + Right * Cell.Y) * CellCm;
                    const auto Delta = Context.Coordinates.TangentDelta(From.Point, Target);
                    if (!Delta) continue;
                    const double Distance = Delta->Size();
                    if (Distance <= UE_KINDA_SMALL_NUMBER || Distance > MaxEdgeCm) continue;
                    const auto Trace = TraceSegment(Context, From.Point, *Delta / Distance, Distance, ESurfaceUse::Plan);
                    const auto* Segment = Trace.TryGet<FSurfaceSegment>();
                    if (!Segment) continue;

                    int32 To;
                    if (Known)
                    {
                        To = *Known;
                        // 单层图不能把同一径向上相差超过 1 cm 的两层地面连起来。
                        if (FVector::DistSquared(Nodes[To].Point, Segment->EndCm) > 1.) continue;
                    }
                    else
                    {
                        To = Nodes.Add({Cell, Segment->EndCm});
                        Cells.Add(Cell, To);
                    }
                    Edges.Add({To, Segment->LengthCm});
                }
            }
        };

        using FSurfaceAStar = FGraphAStar<FSurfaceGraph>;

        void BuildRoute(const FSurfaceGraph& Graph, const FSurfaceAStar::FNodePool& Pool,
            int32 Index, FPathResult& Result)
        {
            // 非格点末段已先写入。父链只回溯到起点，不把起点当作第一步。
            for (int32 Count = 0; Count < Pool.Num() && Pool.IsValidIndex(Index); ++Count)
            {
                const auto& Node = Pool[Index];
                if (Node.NodeRef == StartRef)
                {
                    Algo::Reverse(Result.PointsCm);
                    Result.Status = EPathStatus::Found;
                    return;
                }
                Result.PointsCm.Add(Graph.Nodes[Node.NodeRef].Point);
                Index = Node.ParentNodeIndex;
            }
            Result.PointsCm.Reset();
            Result.Status = EPathStatus::Stale;
            Result.Reject = EPathReject::Request;
        }

        void SearchSurface(const FTraversalContext& Context, const FPathQuery& Query,
            const FSurfaceGoal& Goal, FPathResult& Result)
        {
            const auto& Beast = *Query.Stamp.Beast.Get();
            if (Goal.Reached(Query.StartCm, Beast, Context.Cost))
            {
                Result.Status = EPathStatus::Found;
                return;
            }
            FSurfaceGraph Graph(Query.StartCm, Goal, Context.Coordinates.UpAt(Query.StartCm));
            FSurfaceAStar Search(Graph);
            auto& Start = Search.NodePool.Add(StartRef);
            Start.TraversalCost = 0.;
            Start.TotalCost = Graph.GetHeuristicCost(StartRef, GoalRef);
            Search.OpenList.Push(Start);

            const double Limit = Goal.Type == EWildGoal::Point ? MaxEdgeCm : CellCm;
            const int32 Budget = FMath::Clamp(Query.NodeBudget, 0, FPathQuery::MaxNodes);
            const double Reach = StepRadius(MaxEdgeCm, Context.ClearanceCm);
            FBox CheckedOrigins(ForceInit);
            int32 Best = INDEX_NONE;
            double BestCost = TNumericLimits<double>::Max();
            while (!Search.OpenList.IsEmpty())
            {
                if (Result.Expanded >= Budget)
                {
                    Result.Status = EPathStatus::BudgetExceeded;
                    return;
                }
                const int32 Index = Search.OpenList.HeapTop();
                const int32 Ref = Search.NodePool[Index].NodeRef;
                const FVector From = Graph.Nodes[Ref].Point;
                // 只申请当前搜索前沿。附近节点复用已检查范围，不为每条候选边重复查询区块。
                if (!CheckedOrigins.IsValid || !CheckedOrigins.IsInsideOrOn(From))
                {
                    CheckedOrigins = FBox::BuildAABB(From, FVector(Reach));
                    if (!PrepareArea(CheckedOrigins.ExpandBy(Reach), Result)) return;
                }
                ++Result.Expanded;
                const bool bReached = Ref != StartRef && Goal.Reached(From, Beast, Context.Cost);
                if (bReached || Goal.ForEachFinish(Context, From, Limit, [&](const FVector& Direction, double Distance)
                {
                    const auto Trace = TraceSegment(Context, From, Direction, Distance, ESurfaceUse::Plan);
                    const auto* Segment = Trace.TryGet<FSurfaceSegment>();
                    if (!Segment || !Goal.Reached(Segment->EndCm, Beast, Context.Cost)) return false;
                    Result.PointsCm.Add(Segment->EndCm);
                    return true;
                }))
                {
                    BuildRoute(Graph, Search.NodePool, Index, Result);
                    return;
                }
                Graph.PrepareEdges(Context, Ref, Search.NodePool);
                Search.ProcessSingleNode(GoalRef, true, Graph, Best, BestCost);
            }
            Result.Status = EPathStatus::NoPath;
        }
    }

    static void SolveSurfacePath(const FPathQuery& Query, FWildCostStep* Cost, FPathResult& Result)
    {
        const FTraversalContext Context{*Query.Stamp.Scene->GetWorld(), Query.HomeCm, Query.LeashCm,
            Query.ClearanceCm, Cost};
        const auto& Center = Context.Coordinates.CenterCm;
        auto Goal = Query.Goal;
        if (Query.StartCm.ContainsNaN() || Query.HomeCm.ContainsNaN() || Goal.CenterCm.ContainsNaN() ||
            Query.StartCm.Equals(Center) || Query.HomeCm.Equals(Center) ||
            (Goal.Type != EWildGoal::Home && Goal.CenterCm.Equals(Center)) ||
            !FMath::IsFinite(Query.LeashCm) || Query.LeashCm <= 0. ||
            !FMath::IsFinite(Query.ClearanceCm) || Query.ClearanceCm <= 0.)
        {
            Result.Reject = EPathReject::Goal;
            return;
        }
        switch (Goal.Type)
        {
        case EWildGoal::Point:
            if (!PrepareArea(Goal.ProjectionBounds(Context), Result)) return;
            if (!Goal.ProjectPoint(Context))
            {
                Result.Status = EPathStatus::NoPath;
                return;
            }
            break;
        case EWildGoal::Home:
            if (Query.Stamp.Target)
            {
                Result.Reject = EPathReject::Goal;
                return;
            }
            Goal.CenterCm = Query.HomeCm;
            break;
        case EWildGoal::Bite:
            // 新查询必须使用本步的目击位置。记忆点和编组点不读取玩家实时坐标。
            if (!Query.Stamp.Target || !FMath::IsFinite(Goal.BiteRangeCm) || Goal.BiteRangeCm <= 0. ||
                !Query.Stamp.Target->Pawn->GetActorLocation().Equals(Goal.CenterCm))
            {
                Result.Reject = EPathReject::Goal;
                return;
            }
            if (FVector::DistSquared(Goal.CenterCm, Query.HomeCm) > FMath::Square(Query.LeashCm + Goal.BiteRangeCm))
            {
                Result.Status = EPathStatus::NoPath;
                return;
            }
            // 只有已在撕咬范围内的候选才会查视线，范围还须覆盖玩家眼位。
            if (!PrepareArea(FBox::BuildAABB(Goal.CenterCm, FVector(FMath::Max(Goal.BiteRangeCm, 50.))), Result))
                return;
            break;
        default:
            Result.Reject = EPathReject::Goal;
            return;
        }
        SearchSurface(Context, Query, Goal, Result);
    }

    FPathResult FindRoute(const FPathQuery& Query, FWildCostStep* Cost)
    {
        check(IsInGameThread());
        FWildCostTimer Timer(Cost, &FWildCostStep::Path);
        FPathResult Result;
        Result.Stamp = Query.Stamp;
        Result.Reject = CheckPathStamp(Query.Stamp);
        if (Result.Reject == EPathReject::None)
        {
            SolveSurfacePath(Query, Cost, Result);
            if (const auto Reject = CheckPathStamp(Query.Stamp); Reject != EPathReject::None)
            {
                Result.PointsCm.Reset();
                Result.PendingArea.Init();
                Result.Status = EPathStatus::Stale;
                Result.Reject = Reject;
            }
        }
        if (Cost)
        {
            ++Cost->Requests;
            Cost->Expanded += Result.Expanded;
            if (Result.Status == EPathStatus::BudgetExceeded) ++Cost->Budget;
            if (Result.Status == EPathStatus::Stale) ++Cost->Stale;
        }
        return Result;
    }
}
