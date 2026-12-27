#include "Planet/GHResourcePlanner.h"
#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeLayout.h"
#include "Algo/Reverse.h"
#include <queue>

namespace GH::Planet
{
    namespace
    {
        constexpr double GroveRadiusM = 14.;
        struct FWaypoint
        {
            FVector Point;
            int32 Cost = MAX_int32;
            int32 Previous = INDEX_NONE;
        };

        // 以一米步长预筛坡度和河床，给角色胶囊和树干留空。选定后仍由专服实测碰撞。
        bool ClearEdge(const FHomeTerrain& Field, const FHomeClimate& Climate,
            TConstArrayView<const FTree*> Trees, FVector A, FVector B)
        {
            const int32 Steps = FMath::CeilToInt32(FVector::Dist(A, B));
            double Last = A.Size() - Field.Radius();
            for (int32 I = 1; I <= Steps; ++I)
            {
                const FVector Unit = FMath::Lerp(A, B, double(I) / Steps).GetSafeNormal();
                const double Height = Field.SurfaceHeight(Unit);
                if (FMath::Abs(Height - Last) > .40 || Climate.Incision(Unit) > 0.) return false;
                Last = Height;
            }
            for (const FTree* Tree : Trees)
                if (FMath::PointDistToSegment(Tree->RootM, A, B) < 1.1) return false;
            return true;
        }

        // 终点本身在岸上，四米内能找到第一棵树，附近还有同片林木可采。
        bool AtGrove(const FHomeTerrain& Field, FVector P, TConstArrayView<const FTree*> Trees,
            TArray<int32>& Ids)
        {
            if (Field.Environment(P).Bank <= 0.) return false;
            Ids.Reset();
            bool bNear = false;
            for (const FTree* Tree : Trees)
            {
                const double D2 = FVector::DistSquared(P, Tree->RootM);
                if (D2 <= GroveRadiusM * GroveRadiusM) Ids.Add(Tree->Id);
                bNear |= D2 <= 4. * 4.;
            }
            return bNear && Ids.Num() >= 2;
        }

        // 从台地沿气候网做有界 Dijkstra，按毫米路长、顶点编号依次出队。
        bool FindGrove(const FHomeTerrain& Field, const FHomeClimate& Climate, FResourceRoute& Route)
        {
            const auto& Grid = Climate.SurfaceGrid();
            const auto Directions = Grid.directions();
            const FVector Start = Field.Landmarks().Plateau;
            const auto Face = Grid.locate(ToPointM(Start));
            if (!Face) return false;
            const double LimitM = Field.Radius() * .8;
            TArray<const FTree*> Local;
            for (const auto& Tree : Field.Trees())
                if (FVector::DistSquared(Tree.RootM, Start) <= FMath::Square(LimitM + GroveRadiusM))
                    Local.Add(&Tree);

            TArray<FWaypoint> Nodes;
            Nodes.SetNum(int32(Directions.size()));
            using FEntry = std::pair<int32, int32>;
            std::priority_queue<FEntry, std::vector<FEntry>, std::greater<>> Queue;
            const auto Visit = [&](int32 Index, int32 Previous, FVector From, int32 Cost)
            {
                auto& Node = Nodes[Index];
                if (Node.Cost <= Cost) return;
                const FVector Unit = FromPointM(Directions[Index]);
                const FVector P = Unit * (Field.Radius() + Field.SurfaceHeight(Unit));
                const int32 Total = Cost + FMath::RoundToInt32(FVector::Dist(From, P) * 1000.);
                if (Total >= Node.Cost || Total > LimitM * 1000.) return;
                if (FVector::DistSquared(P, Start) > 16. * 16. && Field.IsReserved(P)) return;
                if (!ClearEdge(Field, Climate, Local, From, P)) return;
                Node = {P, Total, Previous};
                Queue.emplace(Total, Index);
            };
            for (uint32 I : Grid.triangles()[Face->triangle]) Visit(I, INDEX_NONE, Start, 0);
            while (!Queue.empty())
            {
                const auto [Cost, Index] = Queue.top();
                Queue.pop();
                const auto& Here = Nodes[Index];
                if (Here.Cost != Cost) continue;
                if (FVector::Dist(Here.Point, Start) >= .2 * Field.Radius() &&
                    AtGrove(Field, Here.Point, Local, Route.TreeIds))
                {
                    for (int32 I = Index; I != INDEX_NONE; I = Nodes[I].Previous)
                        Route.PointsM.Add(Nodes[I].Point);
                    Route.PointsM.Add(Start);
                    Algo::Reverse(Route.PointsM);
                    return true;
                }
                for (uint32 Next : Grid.neighbors(Index)) Visit(Next, Index, Here.Point, Cost);
            }
            return false;
        }
    }

    TArray<FResourceRoute> PlanResourceRoutes(const FHomeTerrain& Field, const FHomeClimate& Climate,
        const FHomeLayout& Layout)
    {
        TArray<FResourceRoute> Routes;
        auto& Wood = Routes.AddDefaulted_GetRef();
        Wood.Kind = EResourceRoute::Wood;
        if (!FindGrove(Field, Climate, Wood)) return {};
        auto& Copper = Routes.AddDefaulted_GetRef();
        Copper.Kind = EResourceRoute::Copper;
        Copper.PointsM = Layout.Trail;
        // 山口路尾与矿道首点共用洞口。
        Copper.PointsM.Append(Layout.MineFloor.GetData() + 1, Layout.MineFloor.Num() - 1);
        for (auto& Route : Routes)
            for (int32 I = 1; I < Route.PointsM.Num(); ++I)
                Route.LengthM += FVector::Dist(Route.PointsM[I - 1], Route.PointsM[I]);
        return Routes;
    }
}
