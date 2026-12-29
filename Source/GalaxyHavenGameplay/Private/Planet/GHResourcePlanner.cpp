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
        bool ClearEdge(const FHomeTerrain& Field, TConstArrayView<const FTree*> Trees, FVector A, FVector B)
        {
            const int32 Steps = FMath::CeilToInt32(FVector::Dist(A, B));
            double Last = A.Size() - Field.Radius();
            for (int32 I = 1; I <= Steps; ++I)
            {
                const FVector Unit = FMath::Lerp(A, B, double(I) / Steps).GetSafeNormal();
                FEnvironment Env;
                const double Height = Field.SurfaceHeight(Unit, &Env);
                if (FMath::Abs(Height - Last) > .40 || Env.WaterBed()) return false;
                const FVector Point = Unit * (Field.Radius() + Height);
                if (FVector::DistSquared(Point, Field.Landmarks().Plateau) > 16. * 16. && Field.IsReserved(Point))
                    return false;
                Last = Height;
            }
            for (const FTree* Tree : Trees)
                if (FMath::PointDistToSegment(Tree->RootM, A, B) < 1.1) return false;
            return true;
        }

        // 终点本身在岸上，四米内能找到第一棵树，附近还有同片林木可采。
        bool AtGrove(FVector P, TConstArrayView<const FTree*> Trees,
            TArray<int32>& Ids)
        {
            Ids.Reset();
            bool bNear = false;
            for (const FTree* Tree : Trees)
            {
                const double D2 = FVector::DistSquared(P, Tree->RootM);
                if (D2 <= GroveRadiusM * GroveRadiusM) Ids.Add(Tree->Id);
                bNear |= D2 <= NearTreeM * NearTreeM;
            }
            return bNear && Ids.Num() >= 2;
        }

        // 只在终点比较林地条件。路长相近时优先缓坡、厚土、湿润的林地，最多多走一个林区半径。
        int32 GrovePenaltyMm(const FEnvironment& Env)
        {
            const double Gentle = 1. - FMath::SmoothStep(.1, .4, Env.RegionalGrade);
            const double Deep = FMath::SmoothStep(.5, 2., Env.SoilDepthM);
            return FMath::RoundToInt32(GroveRadiusM * 1000. * (1. - Gentle * Deep * Env.Moisture));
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
            int32 BestScore = MAX_int32, Best = INDEX_NONE;
            TArray<int32> Nearby;
            const auto Visit = [&](int32 Index, int32 Previous, FVector From, int32 Cost)
            {
                auto& Node = Nodes[Index];
                if (Node.Cost <= Cost) return;
                const FVector Unit = FromPointM(Directions[Index]);
                const FVector P = Unit * (Field.Radius() + Field.SurfaceHeight(Unit));
                const int32 Total = Cost + FMath::CeilToInt32(FVector::Dist(From, P) * 1000.);
                if (Total >= Node.Cost || Total >= BestScore || Total > LimitM * 1000.) return;
                if (!ClearEdge(Field, Local, From, P)) return;
                Node = {P, Total, Previous};
                Queue.emplace(Total, Index);
            };
            for (uint32 I : Grid.triangles()[Face->triangle]) Visit(I, INDEX_NONE, Start, 0);
            while (!Queue.empty())
            {
                const auto [Cost, Index] = Queue.top();
                Queue.pop();
                if (Cost >= BestScore) break;
                const auto& Here = Nodes[Index];
                if (Here.Cost != Cost) continue;
                if (FVector::Dist(Here.Point, Start) >= .2 * Field.Radius())
                {
                    const auto Env = Field.Environment(Here.Point);
                    const int32 Score = Cost + GrovePenaltyMm(Env);
                    if (Env.Bank > 0. && Score < BestScore && AtGrove(Here.Point, Local, Nearby))
                    {
                        Best = Index;
                        BestScore = Score;
                        Swap(Route.TreeIds, Nearby);
                    }
                }
                for (uint32 Next : Grid.neighbors(Index)) Visit(Next, Index, Here.Point, Cost);
            }
            if (Best == INDEX_NONE) return false;
            for (int32 I = Best; I != INDEX_NONE; I = Nodes[I].Previous)
                Route.PointsM.Add(Nodes[I].Point);
            // 台地中心也可能是气候网顶点，去掉重合的首段并保留精确起点。
            if (Route.PointsM.Last().Equals(Start, .001)) Route.PointsM.Last() = Start;
            else Route.PointsM.Add(Start);
            Algo::Reverse(Route.PointsM);
            return true;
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
