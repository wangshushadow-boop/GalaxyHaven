#include "Planet/GHHomeForest.h"
#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"
#include "Data/GHPlanetRows.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <cmath>

namespace GH::Planet
{
    namespace
    {
        struct FSeedling
        {
            FTree Tree;
            uint32 Priority;
        };

        // 初林的生态分带同时用于存活筛选和统计。岸带按距水边的权重向外变疏。
        enum EForestZone : uint8 { WaterBed, Shore, WetWood, SparseWood, BareLand, ForestZoneCount };

        EForestZone ForestZone(const FEnvironment& Env, double HeightM)
        {
            if (Env.River > 0. || Env.Lake > 0.) return WaterBed;
            if (Env.Bank > 0.) return Shore;
            if (HeightM >= 6. || Env.Moisture < .4) return BareLand;
            return Env.Moisture >= .75 ? WetWood : SparseWood;
        }

        double ForestCover(const FEnvironment& Env, double HeightM)
        {
            switch (ForestZone(Env, HeightM))
            {
            case Shore: return FMath::Lerp(.15, 1., Env.Bank);
            case WetWood: return .15;
            case SparseWood: return .03;
            default: return 0.;
            }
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

        // 根点与碰撞都按毫米取整。坡度在树根四周一米内估算，拒绝陡岩和薄洞顶。
        double Suitability(const FHomeTerrain& Field, FVector Root, FVector X, FVector Y, const FEnvironment& Env)
        {
            if (Env.River > 0. || Env.Lake > 0. || Field.IsReserved(Root)) return 0.;
            const double Temperature = FMath::Clamp((Env.TemperatureC + 6.) / 15., 0., 1.) *
                FMath::Clamp((44. - Env.TemperatureC) / 16., 0., 1.);
            const double Humidity = FMath::Clamp(Env.Moisture * 1.45, 0., 1.);
            if (Temperature * Humidity <= 0.) return 0.;
            const double DX = Field.SurfaceHeight(Root + X) - Field.SurfaceHeight(Root - X);
            const double DY = Field.SurfaceHeight(Root + Y) - Field.SurfaceHeight(Root - Y);
            const double Slope = .5 * std::sqrt(DX * DX + DY * DY);
            if (Slope >= .65) return 0.;
            const FVector Up = Root.GetSafeNormal();
            const FVector Below = Root - Up * .8;
            const FIntVector Probe = Bucket(Below + FVector(.5));
            if (Field.MaterialAt(Probe) != Inventory::Soil) return 0.;
            return Temperature * Humidity * (1. - FMath::SmoothStep(.18, .65, Slope));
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
        TArray<FSeedling> Candidates;
        for (int32 I = 0; I < int32(Directions.size()); ++I)
        {
            const uint32 Key = Galaxy::Sample(Seed, std::to_string(I));
            const double Roll = Galaxy::Sample(Key, "survival") * 0x1p-32;
            if (Roll >= Cover) continue;
            const auto Frame = gametools::planet::local_frame(Directions[I]);
            if (!Frame) continue;
            const FVector X = FromPointM(Frame->right), Y = FromPointM(Frame->back);
            const FVector Offset = X * (Galaxy::Sample(Key, "x") * 0x1p-32 - .5) +
                Y * (Galaxy::Sample(Key, "y") * 0x1p-32 - .5);
            const FVector Up = (FromPointM(Directions[I]) * Field.Radius() + Offset * 5.).GetSafeNormal();
            const double H = Field.SurfaceHeight(Up);
            const FVector Root = (Up * (Field.Radius() + H)).GridSnap(.001);
            // 初林按实际树根归带，避免毫米取整后落在河床内，或与采集路线查询不一致。
            const auto Env = bForest ? Field.Environment(Root) : Climate.Environment(Up, H);
            const double Chance = bForest ? Cover * ForestCover(Env, Root.Size() - Field.Radius()) : Cover;
            if (Roll >= Chance || Roll >= Chance * Suitability(Field, Root, X, Y, Env)) continue;
            const uint32 Size = Galaxy::Sample(Key, "size") % 301;
            const FTree Tree{I + 1, Root, 4. + Size * .01, .17 + (Size * 3 / 10) * .001};
            Candidates.Add(FSeedling{Tree, Galaxy::Sample(Key, "priority")});
        }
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
        // 记录各带网格采样数和实际树数。顶点分布近似均匀，采样占比不等于精确面积。
        int32 Samples[ForestZoneCount]{}, Trees[ForestZoneCount]{};
        const auto Directions = Climate.SurfaceGrid().directions();
        for (const auto& Direction : Directions)
        {
            const FVector Unit = FromPointM(Direction);
            const double H = Field.SurfaceHeight(Unit);
            ++Samples[ForestZone(Climate.Environment(Unit, H), H)];
        }
        for (const auto& Tree : Field.Trees())
            ++Trees[ForestZone(Field.Environment(Tree.RootM), Tree.RootM.Size() - Field.Radius())];
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven forest diameter_m=%d samples=%d bed=%d bank=%d wet=%d sparse=%d bare=%d ")
            TEXT("trees=%d bank_trees=%d wet_trees=%d sparse_trees=%d wood=%d"),
            FMath::RoundToInt32(Field.Radius() * 2.), int32(Directions.size()), Samples[WaterBed], Samples[Shore],
            Samples[WetWood], Samples[SparseWood], Samples[BareLand], Field.Trees().Num(), Trees[Shore],
            Trees[WetWood], Trees[SparseWood], Field.Trees().Num() * Field.TreeWood());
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
