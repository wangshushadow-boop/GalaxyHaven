#include "Planet/GHHomeTerrain.h"
#include "Planet/GHHomeLayout.h"
#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeForest.h"
#include "Planet/GHResourcePlanner.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/planet/path.hpp>
#include <gametools/planet/sphere.hpp>
#include <gametools/terrain/field.hpp>
#include <cmath>
#include <limits>

THIRD_PARTY_INCLUDES_START
#include <FastNoiseLite.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Planet
{
    namespace
    {
        namespace Sphere = gametools::planet;
        namespace Terrain = gametools::terrain;

        // 算法、坐标约定和量化规则随地表版本更新，独立于星图版本。
        constexpr int32 SurfaceVersion = 6;

        TOptional<FGHPlanetGeneration> Describe(const FString& Id, int32 Diameter, uint32 Seed,
            int32 Candidate, const FString& TemplateId, FGHPlanetTemplateRow& Config)
        {
            const bool bForest = Id.Equals(TEXT("A1"), ESearchCase::CaseSensitive);
            if (!bForest && !Id.Equals(TEXT("H1"), ESearchCase::CaseSensitive)) return {};
            if (Candidate < 0 || bForest != TemplateId.Equals(TEXT("Forest"), ESearchCase::CaseSensitive) ||
                !(bForest ? FMath::IsWithinInclusive(Diameter, 400, 600) :
                    FMath::IsWithinInclusive(Diameter, 180, 240))) return {};
            if (const FString Error = Data::ReadPlanetTemplate(TemplateId, Config); !Error.IsEmpty())
            {
                UE_LOG(LogTemp, Error, TEXT("星球模板加载失败 %s"), *Error);
                return {};
            }
            if (Candidate >= Config.CandidateLimit) return {};
            // 只按固定顺序摘要生成参数，排除备注和结构体填充字节。
            FString Values = Config.TemplateId;
            for (int32 Value : {Config.ReliefM, Config.RegionScaleM, Config.RidgeHeightM, Config.RidgeHalfWidthM,
                Config.CaveRadiusM, Config.CaveDepthM, Config.SoilDepthM, Config.PlateauRadiusM, Config.PassOffsetM,
                Config.WallThicknessM, Config.MinCopper, Config.MinStone, Config.CandidateLimit,
                Config.BaseTemperatureC, Config.RainfallMm, Config.RunoffPercent, Config.RiverThresholdM3,
                Config.TreeCoverPercent, Config.TreeSpacingM, Config.TreeWood})
                Values += TEXT("|") + LexToString(Value);
            FGHPlanetGeneration Result;
            Result.PlanetId = Id;
            Result.DiameterM = Diameter;
            Result.TerrainSeed = Seed;
            Result.TemplateId = Config.TemplateId;
            Result.ConfigCRC = FCrc::StrCrc32(*Values);
            Result.GeneratorVersion = SurfaceVersion;
            Result.Candidate = Candidate;
            return Result;
        }

        double QuantizeM(double Meters)
        {
            return std::round(Meters * 1000.) / 1000.;
        }

        FastNoiseLite MakeNoise(uint32 Seed, const char* Key, double Scale)
        {
            FastNoiseLite Noise(static_cast<int32>(Galaxy::Sample(Seed, Key)));
            Noise.SetFrequency(float(1. / Scale));
            Noise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2S);
            return Noise;
        }

        double NoiseAt(const FastNoiseLite& Noise, FPointM P)
        {
            return Noise.GetNoise(float(P[0]), float(P[1]), float(P[2]));
        }
    }

    TOptional<FGHPlanetGeneration> DescribePlanet(const FString& PlanetId, int32 DiameterM, uint32 TerrainSeed,
        int32 Candidate, const FString& TemplateId)
    {
        FGHPlanetTemplateRow Config;
        return Describe(PlanetId, DiameterM, TerrainSeed, Candidate, TemplateId, Config);
    }

    // 建立时冻结模板、路径和噪声。工作线程只读，不查数据表，也不消费随机流。
    struct FInitialTerrain
    {
        FGHPlanetTemplateRow Config;
        double RadiusM = 0;
        FastNoiseLite Region, Detail, Iron, Copper;
        FHomeLayout Layout;
        FHomeClimate Climate;
        TArray<FTree> Forest;
        TArray<FResourceRoute> Routes;
        uint32 Seed = 0, Ecology = 0;
        uint32 Materials = 0, Landmarks = 0;

        bool Build(const FGHPlanetGeneration& G, const FGHPlanetTemplateRow& Template)
        {
            Config = Template;
            RadiusM = G.DiameterM * .5;
            Seed = Galaxy::Sample(G.TerrainSeed, "candidate/" + std::to_string(G.Candidate));
            Region = MakeNoise(Seed, "land/region", Config.RegionScaleM);
            Detail = MakeNoise(Seed, "land/detail", 12);
            Iron = MakeNoise(Seed, "ore/iron", 7);
            Copper = MakeNoise(Seed, "ore/copper", 6);

            if (!Layout.Build(Seed, RadiusM, Config)) return false;
            return Climate.Build(Seed, RadiusM, Config, Layout, [this](FVector Unit) { return BaseHeight(Unit); });
        }

        bool Populate(const FHomeTerrain& Field)
        {
            Forest = GrowForest(Field, Climate, Config, Galaxy::Sample(Seed, "trees"));
            if (Config.TemplateId != TEXT("Forest")) return true;
            Routes = PlanResourceRoutes(Field, Climate, Layout);
            return !Routes.IsEmpty();
        }

        double Natural(FVector Unit) const
        {
            const auto P = ToPointM(Unit * RadiusM);
            return 8 * NoiseAt(Region, P) + 1.4 * NoiseAt(Detail, P);
        }

        double BaseHeight(FVector Unit) const
        {
            const double Limit = Config.ReliefM;
            return FMath::Clamp(Layout.Shape(Unit, Natural(Unit), Config), -Limit, Limit);
        }

        double Height(FPointM Direction) const
        {
            const FVector Unit = FromPointM(Direction);
            return QuantizeM(FMath::Max(-double(Config.ReliefM), BaseHeight(Unit) - Climate.Incision(Unit)));
        }

        double Density(FVector Position) const
        {
            if (Position.IsZero()) return -RadiusM;
            const FPointM P = ToPointM(Position);
            const double H = Height(*Sphere::radial_direction(P));
            double D = *Terrain::shell_density(P, RadiusM, H);
            D = Layout.Cave.Carve(Position, D);
            for (const auto& Adit : Layout.Adit) D = Adit.Carve(Position, D);
            return QuantizeM(D);
        }

        Inventory::EResource Material(FVector Position) const
        {
            using namespace Inventory;
            const FPointM P = ToPointM(Position);
            // 天然埋深只看地表起伏。洞壁接近零密度时仍可露出矿脉。
            if (!Position.IsZero() &&
                QuantizeM(RadiusM + Height(*Sphere::radial_direction(P)) - Position.Size()) <= Config.SoilDepthM)
                return Soil;
            if (Layout.CopperSeam(Position)) return CopperOre;
            if (std::round(NoiseAt(Iron, P) * 10000.) > 4700) return IronOre;
            if (std::round(NoiseAt(Copper, P) * 10000.) > 4800) return CopperOre;
            return Stone;
        }
    };

    TOptional<FGHPlanetGeneration> FHomeTerrain::SelectPlanet(const UWorld& World, const FString& PlanetId,
        int32 DiameterM, uint32 TerrainSeed, const FString& TemplateId)
    {
        const double Start = FPlatformTime::Seconds();
        FGHPlanetTemplateRow Config;
        auto G = Describe(PlanetId, DiameterM, TerrainSeed, 0, TemplateId, Config);
        if (!G)
        {
            UE_LOG(LogTemp, Error, TEXT("生成参数无效 id=%s diameter=%d seed=%u template=%s"), *PlanetId, DiameterM, TerrainSeed, *TemplateId);
            return {};
        }
        for (; G->Candidate < Config.CandidateLimit; ++G->Candidate)
        {
            auto InitialWorld = MakeShared<FInitialTerrain>();
            if (!InitialWorld->Build(*G, Config))
            {
                UE_LOG(LogTemp, Display, TEXT("%s 拒绝候选 seed=%u candidate=%d rule=地貌路径或排水无效"), *PlanetId, TerrainSeed, G->Candidate);
                continue;
            }
            const auto& Layout = InitialWorld->Layout;
            // 先淘汰需要大幅削山或填谷的台地，再为局部现场建立碰撞。
            const FVector Site = Layout.Sites.Plateau;
            const double Change = Site.Size() - InitialWorld->RadiusM - InitialWorld->Natural(Site.GetSafeNormal());
            const FHomeTerrain Field(InitialWorld);
            FString Reason;
            if (FMath::Abs(Change) > 6.) Reason = TEXT("台地整地量超过六米");
            else if (PlanetId == TEXT("A1") && !InitialWorld->Populate(Field)) Reason = TEXT("找不到可达的河岸林");
            else Reason = CheckHomeCandidate(World, Field, Layout, Config);
            if (Reason.IsEmpty())
            {
                UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf select id=%s diameter_m=%d seed=%u candidate=%d select_ms=%.3f"),
                    *PlanetId, DiameterM, TerrainSeed, G->Candidate, (FPlatformTime::Seconds() - Start) * 1000.);
                if (!Field.Routes().IsEmpty()) LogForestDistribution(Field, InitialWorld->Climate);
                return G;
            }
            UE_LOG(LogTemp, Display, TEXT("%s 拒绝候选 seed=%u candidate=%d rule=%s"), *PlanetId, TerrainSeed, G->Candidate, *Reason);
        }
        UE_LOG(LogTemp, Error, TEXT("%s 生成失败 seed=%u candidates=%d"), *PlanetId, TerrainSeed, Config.CandidateLimit);
        return {};
    }

    TSharedPtr<FHomeTerrain> FHomeTerrain::Create(const FGHPlanetGeneration& Generation)
    {
        FGHPlanetTemplateRow Config;
        const auto Local = Describe(Generation.PlanetId, Generation.DiameterM, Generation.TerrainSeed,
            Generation.Candidate, Generation.TemplateId, Config);
        if (!Local || !(*Local == Generation)) return {};
        auto World = MakeShared<FInitialTerrain>();
        if (!World->Build(Generation, Config)) return {};
        TSharedPtr<FHomeTerrain> Field = MakeShareable(new FHomeTerrain(World));
        if (!World->Populate(*Field)) return {};
        World->Materials = World->Layout.SampleMaterials(*Field);
        World->Landmarks = World->Layout.Fingerprint(World->Routes);
        World->Ecology = ForestCRC(World->Forest, World->Climate.Fingerprint());
        return Field;
    }

    double FHomeTerrain::Radius() const { return Initial->RadiusM; }
    const FHomeLandmarks& FHomeTerrain::Landmarks() const { return Initial->Layout.Sites; }
    TConstArrayView<FVector> FHomeTerrain::ApproachTrail() const
    {
        const auto& Trail = Initial->Layout.Trail;
        const int32 Pass = Trail.IndexOfByKey(Landmarks().Pass);
        if (Pass < 1 || Trail[0] != Landmarks().Plateau) return {};
        return {Trail.GetData(), Pass + 1};
    }
    TConstArrayView<FResourceRoute> FHomeTerrain::Routes() const { return Initial->Routes; }
    bool FHomeTerrain::IsReserved(FVector P) const
    {
        if (Initial->Layout.Reserved(P, Initial->Config.PlateauRadiusM)) return true;
        for (const auto& Route : Routes())
            if (Route.Kind == EResourceRoute::Wood)
                for (int32 I = 1; I < Route.PointsM.Num(); ++I)
                    if (FMath::PointDistToSegment(P, Route.PointsM[I - 1], Route.PointsM[I]) < 2.) return true;
        return false;
    }
    uint32 FHomeTerrain::MaterialCRC() const { return Initial->Materials; }
    uint32 FHomeTerrain::LandmarkCRC() const { return Initial->Landmarks; }
    uint32 FHomeTerrain::EnvironmentCRC() const { return Initial->Ecology; }
    uint32 FHomeTerrain::DecorationSeed() const { return Galaxy::Sample(Initial->Seed, "decoration"); }
    uint32 FHomeTerrain::WildlifeSeed() const { return Galaxy::Sample(Initial->Seed, "wildlife/v1"); }
    TConstArrayView<FTree> FHomeTerrain::Trees() const { return Initial->Forest; }
    int32 FHomeTerrain::TreeWood() const { return Initial->Config.TreeWood; }

    TArray<FSurfaceSite> FHomeTerrain::BuildSurfaceSites() const
    {
        auto Directions = Initial->Climate.SurfaceGrid().directions();
        if (Directions.size() != 2562)
        {
            // 初林气候网更密，独立选取四级球网，不依赖不同细分层的编号关系。
            static const auto Grid = Sphere::SphereGrid::build(4);
            if (!Grid) return {};
            Directions = Grid->directions();
        }

        // 首次探索只走到山口，完整主路和木材路线仍由 IsReserved 保护。
        TArray<FPointM> Approach;
        for (const FVector& P : ApproachTrail()) Approach.Add(ToPointM(P));

        const uint32 Seed = WildlifeSeed();
        const double R = Radius();
        const auto Plateau = ToPointM(Landmarks().Plateau);
        TArray<FSurfaceSite> Sites;
        Sites.Reserve(int32(Directions.size()));
        for (const auto& Direction : Directions)
        {
            const int32 Id = Sites.Num();
            const auto Jitter = [Seed, Id](uint32 Axis)
            {
                return (SiteTicket(Seed, "jitter", {uint32(Id), Axis}) + .5) / 2147483648. - 1.;
            };
            const auto Frame = Sphere::local_frame(Direction);
            if (!Frame) return {};
            const FVector Up = (FromPointM(Direction) + .015 *
                (Jitter(0) * FromPointM(Frame->right) + Jitter(1) * FromPointM(Frame->back))).GetSafeNormal();
            const auto V = ToPointM(Up);
            const auto PlateauArc = Sphere::arc_length(V, Plateau, R);
            if (!PlateauArc) return {};
            double Arc = std::numeric_limits<double>::infinity();
            FVector Closest = FVector::ZeroVector;
            if (!Approach.IsEmpty())
            {
                const auto Nearest = Sphere::closest_on_path(V, {Approach.GetData(), size_t(Approach.Num())}, R);
                if (!Nearest) return {};
                Arc = Nearest->distance;
                Closest = FromPointM(Nearest->closest);
            }
            const double Height = R + SurfaceHeight(Up);
            if (!FMath::IsFinite(Height) || Height <= 0.) return {};
            Sites.Add({Id, Up * Height, *PlateauArc, Arc, Closest});
        }
        return Sites;
    }

    FEnvironment FHomeTerrain::Environment(FVector Direction) const
    {
        const auto Unit = Sphere::radial_direction(ToPointM(Direction));
        return Unit ? Initial->Climate.Environment(FromPointM(*Unit), Initial->Height(*Unit)) : FEnvironment{};
    }

    double FHomeTerrain::OuterRadius() const
    {
        return FMath::Max(Radius() + Initial->Config.ReliefM, EditedRadiusM);
    }

    double FHomeTerrain::SurfaceHeight(FVector Direction) const
    {
        const auto Unit = Sphere::radial_direction(ToPointM(Direction));
        return Unit ? Initial->Height(*Unit) : 0.;
    }

    void FHomeTerrain::SampleSurfaceGrid(TArray<FVector>& PointsM, TArray<FIntVector>& Faces) const
    {
        const auto& Grid = Initial->Climate.SurfaceGrid();
        PointsM.Reset(int32(Grid.directions().size()));
        Faces.Reset(int32(Grid.triangles().size()));
        for (const auto& Up : Grid.directions())
            PointsM.Add(FromPointM(Up) * (Radius() + Initial->Height(Up)));
        for (const auto& Face : Grid.triangles())
            Faces.Emplace(int32(Face[0]), int32(Face[1]), int32(Face[2]));
    }

    double FHomeTerrain::Density(FIntVector Point) const
    {
        if (const float* Value = Changes.Find(Point)) return *Value;
        return Initial->Density(FVector(Point));
    }

    bool FHomeTerrain::IsSolid(FVector LocalM) const
    {
        if (LocalM.ContainsNaN() || LocalM.Size() > OuterRadius() + 2.) return false;
        const FIntVector Base(FMath::FloorToInt(LocalM.X), FMath::FloorToInt(LocalM.Y), FMath::FloorToInt(LocalM.Z));
        const FVector T = LocalM - FVector(Base);
        double Value = 0.;
        for (int32 Z = 0; Z <= 1; ++Z)
        for (int32 Y = 0; Y <= 1; ++Y)
        for (int32 X = 0; X <= 1; ++X)
            Value += Density(Base + FIntVector(X,Y,Z)) *
                (X ? T.X : 1.-T.X) * (Y ? T.Y : 1.-T.Y) * (Z ? T.Z : 1.-T.Z);
        return Value < 0.;
    }

    Inventory::EResource FHomeTerrain::MaterialAt(FIntVector Point) const
    {
        if (Density(Point) >= 0) return Inventory::ResourceCount;
        if (const auto* Value = Placed.Find(Point)) return *Value;
        return Initial->Material(FVector(Point));
    }

    bool FHomeTerrain::MayHaveSurface(const FChunkSamples& Samples) const
    {
        // 深层隧道和高空填土独立于天然球壳。外扩范围也覆盖洞壁法线。
        if (EditedChunks.Contains(Samples.Key)) return true;
        const FBox Block(FVector(Samples.Min), FVector(Samples.Max));
        const auto& Layout = Initial->Layout;
        if (Layout.Cave.Box.Intersect(Block)) return true;
        for (const auto& Adit : Layout.Adit)
            if (Adit.Box.Intersect(Block)) return true;

        const double Relief = Initial->Config.ReliefM;
        const FVector Farthest = Block.GetCenter().GetAbs() + Block.GetExtent();
        return Block.ComputeSquaredDistanceToPoint(FVector::ZeroVector) <= FMath::Square(Radius() + Relief) &&
            Farthest.SizeSquared() >= FMath::Square(Radius() - Relief);
    }

    FHomeTerrain FHomeTerrain::GeometrySnapshot(ESurfaceSource Source) const
    {
        FHomeTerrain Field(Initial);
        if (Source != ESurfaceSource::Natural)
        {
            Field.Changes = Changes;
            Field.EditedChunks = EditedChunks;
            Field.EditedRadiusM = EditedRadiusM;
            if (Source == ESurfaceSource::Colored) Field.Placed = Placed;
        }
        return Field;
    }
}
