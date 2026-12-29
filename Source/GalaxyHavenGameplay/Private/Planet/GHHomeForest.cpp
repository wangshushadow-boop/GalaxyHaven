#include "Planet/GHHomeForest.h"
#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetNoise.h"
#include "Planet/GHPlanetSpace.h"
#include "Async/ParallelFor.h"
#include "Data/GHPlanetRows.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/planet/drainage.hpp>
#include <cmath>

namespace GH::Planet
{
    namespace
    {
        struct FSeedling
        {
            FTree Tree;
            uint32 Priority = 0;
        };

        // 分带只做统计。岸带增湿已计入环境，树木不再额外乘一次岸带权重。
        enum EForestZone : uint8 { WaterBed, Shore, WetWood, SparseWood, BareLand, ForestZoneCount };

        EForestZone ForestZone(const FEnvironment& Env, double HeightM)
        {
            if (Env.WaterBed()) return WaterBed;
            if (Env.Bank > 0.) return Shore;
            if (HeightM >= 6. || Env.Moisture < .4) return BareLand;
            return Env.Moisture >= .75 ? WetWood : SparseWood;
        }

        FIntVector Bucket(FVector P)
        {
            return {FMath::FloorToInt32(P.X), FMath::FloorToInt32(P.Y), FMath::FloorToInt32(P.Z)};
        }

        // 按实际米制距离比较，不把球面三角形和显示区块的边界当作隔离带。
        bool Crowded(const TMultiMap<FIntVector, FVector>& Occupied, FIntVector Key, FVector Root, double Spacing)
        {
            for (int32 Z = -1; Z <= 1; ++Z)
            for (int32 Y = -1; Y <= 1; ++Y)
            for (int32 X = -1; X <= 1; ++X)
            {
                const auto Neighbor = Key + FIntVector(X,Y,Z);
                for (auto It = Occupied.CreateConstKeyIterator(Neighbor); It; ++It)
                    if (FVector::DistSquared(Root, It.Value()) < Spacing * Spacing) return true;
            }
            return false;
        }

        // 区域坡度影响生长，根部一米范围的实际坡度和下方实体决定能否扎根。
        bool CanRoot(const FHomeTerrain& Field, FVector Root)
        {
            const FVector Up = Root.GetSafeNormal();
            const FIntVector Probe = Bucket(Root - Up * .8 + FVector(.5));
            return Field.MaterialAt(Probe) == Inventory::Soil && Field.IsSolid(Root - Up * 1.8);
        }

        double SlopeWeight(const FHomeTerrain& Field, FVector Root, double RegionalGrade)
        {
            FVector X, Y;
            Root.GetSafeNormal().FindBestAxisVectors(X, Y);
            const double DX = Field.SurfaceHeight(Root + X) - Field.SurfaceHeight(Root - X);
            const double DY = Field.SurfaceHeight(Root + Y) - Field.SurfaceHeight(Root - Y);
            const double LocalGrade = .5 * std::sqrt(DX * DX + DY * DY);
            return 1. - FMath::SmoothStep(.18, .65, FMath::Max(LocalGrade, RegionalGrade));
        }

        double Suitability(const FEnvironment& Env, double HeightM, bool bForest)
        {
            const double Temperature = FMath::SmoothStep(-6., 9., Env.TemperatureC) *
                (1. - FMath::SmoothStep(28., 44., Env.TemperatureC));
            const double Water = bForest ? FMath::SmoothStep(.4, .95, Env.Moisture) :
                FMath::Min(1., Env.Moisture * 1.45);
            const double Depth = FMath::SmoothStep(.45, 1.6, Env.SoilDepthM);
            const double Lowland = bForest ? 1. - FMath::SmoothStep(4., 6., HeightM) : 1.;
            return Temperature * Water * Depth * Lowland;
        }
    }

    TArray<FTree> GrowForest(const FHomeTerrain& Field, const FHomeClimate& Climate,
        const FGHPlanetTemplateRow& Config, uint32 Seed)
    {
        // 每个共享顶点只提出一个候选。位置、存活、树形和排斥次序各用独立的键。
        const auto Directions = Climate.SurfaceGrid().directions();
        const bool bForest = Config.TemplateId == TEXT("Forest");
        // 初林按球面面积分配树干碰撞预算，半径 300 米时达到同步上限。
        const int32 Limit = bForest ? FMath::RoundToInt32(MaxHomeTrees * FMath::Square(Field.Radius() / 300.)) : 768;
        const double Cover = Config.TreeCoverPercent * .01;
        // 群落按星心位置连续采样，相邻地块共用林缘。并行阶段只写各自的固定槽位。
        const auto Grove = MakePlanetNoise(Seed, "forest/grove", Config.RegionScaleM * .4);
        TArray<FSeedling> Candidates;
        Candidates.SetNum(int32(Directions.size()));
        ParallelFor(Candidates.Num(), [&](int32 I)
        {
            const uint32 Key = Galaxy::Sample(Seed, std::to_string(I));
            const double Roll = Galaxy::Sample(Key, "survival") * 0x1p-32;
            if (Roll >= Cover) return;
            const auto Frame = gametools::planet::local_frame(Directions[I]);
            if (!Frame) return;
            const FVector X = FromPointM(Frame->right), Y = FromPointM(Frame->back);
            const FVector Offset = X * (Galaxy::Sample(Key, "x") * 0x1p-32 - .5) +
                Y * (Galaxy::Sample(Key, "y") * 0x1p-32 - .5);
            const FVector Up = (FromPointM(Directions[I]) * Field.Radius() + Offset * 5.).GetSafeNormal();
            const double Patch = FMath::SmoothStep(-.2, .5, NoiseAt(Grove, ToPointM(Up * Field.Radius())));
            const double Chance = Cover * FMath::Lerp(.08, 1., Patch);
            if (Roll >= Chance) return;
            const FVector Root = (Up * (Field.Radius() + Field.SurfaceHeight(Up))).GridSnap(.001);
            if (Field.IsReserved(Root)) return;
            const auto Env = Field.Environment(Root);
            if (Env.WaterBed() || Env.SoilDepthM <= .45 || Env.RegionalGrade >= .65) return;
            // 所有因子均在 [0,1]。同一随机数已超过概率上界时，省去邻点和实体采样。
            const double Growth = Chance * Suitability(Env, Root.Size() - Field.Radius(), bForest);
            if (Roll >= Growth || Roll >= Growth * SlopeWeight(Field, Root, Env.RegionalGrade)) return;
            if (!CanRoot(Field, Root)) return;
            const uint32 Size = Galaxy::Sample(Key, "size") % 301;
            const FTree Tree{I + 1, Root, 4. + Size * .01, .17 + (Size * 3 / 10) * .001};
            Candidates[I] = {Tree, Galaxy::Sample(Key, "priority")};
        });
        Candidates.RemoveAll([](const FSeedling& S) { return S.Tree.Id == INDEX_NONE; });
        Candidates.Sort([](const FSeedling& A, const FSeedling& B)
        {
            return A.Priority == B.Priority ? A.Tree.Id < B.Tree.Id : A.Priority > B.Priority;
        });

        TArray<FTree> Trees;
        TMultiMap<FIntVector, FVector> Occupied;
        for (const auto& Candidate : Candidates)
        {
            const auto& Tree = Candidate.Tree;
            const auto Key = Bucket(Tree.RootM / Config.TreeSpacingM);
            if (Crowded(Occupied, Key, Tree.RootM, Config.TreeSpacingM)) continue;
            Occupied.Add(Key, Tree.RootM);
            Trees.Add(Tree);
            if (Trees.Num() == Limit) break;
        }
        Trees.Sort([](const FTree& A, const FTree& B) { return A.Id < B.Id; });
        return Trees;
    }

    void LogForestDistribution(const FHomeTerrain& Field, const FHomeClimate& Climate)
    {
        // 用球网顶点分摊的基准球面积估计各带面积，采样数只用于核对分带是否完整。
        int32 Samples[ForestZoneCount]{}, Trees[ForestZoneCount]{};
        double Area[ForestZoneCount]{};
        const auto Areas = gametools::planet::vertex_areas(Climate.SurfaceGrid(), Field.Radius());
        if (!Areas) return;
        const auto Directions = Climate.SurfaceGrid().directions();
        for (int32 I = 0; I < int32(Directions.size()); ++I)
        {
            const FVector Unit = FromPointM(Directions[I]);
            FEnvironment Env;
            const double H = Field.SurfaceHeight(Unit, &Env);
            const auto Zone = ForestZone(Env, H);
            ++Samples[Zone];
            Area[Zone] += (*Areas)[I];
        }
        for (const auto& Tree : Field.Trees())
            ++Trees[ForestZone(Field.Environment(Tree.RootM), Tree.RootM.Size() - Field.Radius())];
        const auto PerHa = [&](EForestZone Zone)
        {
            return Area[Zone] > 0. ? 10000. * Trees[Zone] / Area[Zone] : 0.;
        };
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven forest diameter_m=%d samples=%d bed=%d bank=%d wet=%d sparse=%d bare=%d ")
            TEXT("trees=%d bank_trees=%d wet_trees=%d sparse_trees=%d bare_trees=%d wood=%d ")
            TEXT("bed_m2=%.2f bank_m2=%.2f wet_m2=%.2f sparse_m2=%.2f bare_m2=%.2f ")
            TEXT("bank_per_ha=%.2f wet_per_ha=%.2f sparse_per_ha=%.2f bare_per_ha=%.2f"),
            FMath::RoundToInt32(Field.Radius() * 2.), int32(Directions.size()), Samples[WaterBed], Samples[Shore],
            Samples[WetWood], Samples[SparseWood], Samples[BareLand], Field.Trees().Num(), Trees[Shore],
            Trees[WetWood], Trees[SparseWood], Trees[BareLand], Field.Trees().Num() * Field.TreeWood(),
            Area[WaterBed], Area[Shore], Area[WetWood], Area[SparseWood], Area[BareLand],
            PerHa(Shore), PerHa(WetWood), PerHa(SparseWood), PerHa(BareLand));
    }

    uint32 ForestCRC(TConstArrayView<FTree> Trees, uint32 ClimateCRC)
    {
        uint32 Hash = ClimateCRC;
        for (const auto& Tree : Trees)
        {
            const auto Mm = [](double V) { return FMath::RoundToInt32(V * 1000.); };
            const int32 Values[] = {Tree.Id, Mm(Tree.RootM.X), Mm(Tree.RootM.Y), Mm(Tree.RootM.Z),
                Mm(Tree.HeightM), Mm(Tree.RadiusM)};
            Hash = FCrc::MemCrc32(Values, sizeof(Values), Hash);
        }
        return Hash;
    }
}
