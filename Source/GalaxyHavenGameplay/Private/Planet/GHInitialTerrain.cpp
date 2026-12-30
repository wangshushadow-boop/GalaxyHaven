#include "Planet/GHHomeTerrain.h"
#include "Planet/GHLandform.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHHomeLayout.h"
#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeForest.h"
#include "Planet/GHOreVeins.h"
#include "Planet/GHResourcePlanner.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/planet/drainage.hpp>
#include <gametools/planet/path.hpp>
#include <gametools/planet/sphere.hpp>
#include <gametools/terrain/field.hpp>
#include <limits>

namespace GH::Planet
{
    namespace
    {
        namespace Sphere = gametools::planet;
        namespace Terrain = gametools::terrain;

        // 算法、坐标约定和量化规则随地表版本更新，独立于星图版本。
        constexpr int32 SurfaceVersion = 14;

        TOptional<FGHPlanetGeneration> Describe(const FString& Id, int32 Diameter, uint32 Seed,
            int32 Candidate, const FString& TemplateId, FGHPlanetTemplateRow& Config)
        {
            const auto* Catalog = GetDefault<UGHPlanetCatalog>();
            const auto* Definition = Catalog->Find(Id);
            if (!Definition || Candidate < 0 || !Definition->Allows(TemplateId, Diameter)) return {};
            if (const FString Error = Data::ReadPlanetTemplate(TemplateId, Config); !Error.IsEmpty())
            {
                UE_LOG(LogTemp, Error, TEXT("星球模板加载失败 %s"), *Error);
                return {};
            }
            if (Candidate >= Config.CandidateLimit) return {};
            Config.Role = Definition->Role;
            // 只按固定顺序摘要生成参数，排除备注和结构体填充字节。
            const auto& Radii = *Catalog->Policy(Definition->Streaming);
            FString Values = Id + TEXT("|") + Config.TemplateId + TEXT("|") + Radii.Key;
            for (int32 Value : {int32(Definition->Role), Definition->HomeSlot, Definition->MinDiameterM, Definition->MaxDiameterM, Definition->DefaultDiameterM,
                Radii.CoreM, Radii.ActiveM, Radii.PreloadM, Radii.CacheM, int32(Config.bResourceForest),
                Config.ReliefM, Config.RegionScaleM, Config.RidgeHeightM, Config.RidgeHalfWidthM,
                Config.CaveRadiusM, Config.CaveDepthM, Config.SoilDepthM, Config.PlateauRadiusM, Config.PassOffsetM,
                Config.WallThicknessM, Config.MinCopper, Config.MinStone, Config.CopperMaxGrade, Config.CandidateLimit,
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
        const FGHPlanetTemplateRow Config;
        const uint32 Seed;
        const FLandform Land;
        const FOreVeins Veins;
        FHomeLayout Layout;
        FHomeClimate Climate;
        TArray<FTree> Forest;
        TArray<FResourceRoute> Routes;
        uint32 Ecology = 0, Materials = 0, Landmarks = 0;

        FInitialTerrain(const FGHPlanetGeneration& G, const FGHPlanetTemplateRow& Template)
            : Config(Template), Seed(Galaxy::Sample(G.TerrainSeed, "candidate/" + std::to_string(G.Candidate))),
              Land(Seed, G.DiameterM * .5, Config), Veins(Seed)
        {
        }

        // 双端共用构建次序。先筛掉整地量过大的候选，再计算全局环境和采集路线。
        FString Build(const FHomeTerrain& Field)
        {
            if (!Layout.Build(Seed, Land, Config)) return TEXT("地貌路径无效");
            const FVector Site = Layout.Sites.Plateau;
            const double Change = Site.Size() - Land.Radius - Land.Height(Site.GetSafeNormal(), 1.);
            if (FMath::Abs(QuantizeM(Change)) > 6.) return TEXT("台地整地量超过六米");
            if (!Climate.Build(Seed, Land.Radius, Config, Layout, [this](FVector Unit) { return BaseHeight(Unit); }))
                return TEXT("土层或水文生成无效");
            Forest = GrowForest(Field, Climate, Config, Galaxy::Sample(Seed, "trees"));
            if (Forest.Num() > MaxHomeTrees) return TEXT("树木数量超过同步上限");
            if (Config.bResourceForest)
            {
                Routes = PlanResourceRoutes(Field, Climate, Layout);
                if (Routes.IsEmpty()) return TEXT("找不到可达的河岸林");
            }
            Materials = Layout.SampleMaterials(Field);
            Landmarks = Layout.Fingerprint(Routes);
            Ecology = ForestCRC(Forest, Climate.Fingerprint());
            return {};
        }

        double BaseHeight(FVector Unit, double DetailWeight = 0.) const
        {
            const double H = Layout.Shape(Unit, Land.Height(Unit, DetailWeight), Config);
            return FMath::Clamp(H, -Land.Relief, Land.Relief);
        }

        struct FSurface
        {
            double HeightM, SoilDepthM;
        };

        FSurface Surface(FPointM Direction, FEnvironment* Environment = nullptr) const
        {
            const FVector Unit = FromPointM(Direction);
            const auto Change = Climate.Sample(Unit, Environment);
            const double Ground = BaseHeight(Unit, 1. - Change.BedWeight);
            // 现场的高差余量可能比粗网更小。地表与土厚共用实际搬运量和实际下切量。
            const double Delta = FMath::Clamp(Change.SoilDeltaM, -Land.Relief - Ground, Land.Relief - Ground);
            const double Cut = FMath::Clamp(Ground + Delta + Land.Relief, 0., Change.DepthM);
            const double Height = QuantizeM(Ground + Delta - Cut);
            const double Depth = QuantizeM(FMath::Max(0., Config.SoilDepthM + Delta - Cut));
            if (Environment)
            {
                Environment->TemperatureC = Config.BaseTemperatureC - 26. * Unit.Z * Unit.Z - .4 * Height;
                Environment->SoilDepthM = Depth;
                if (Cut > 0.) Environment->Bank = 0.;
                else Environment->River = Environment->Lake = 0.;
            }
            return {Height, Depth};
        }

        double Density(FVector Position) const
        {
            if (Position.IsZero()) return -Land.Radius;
            const FPointM P = ToPointM(Position);
            const double H = Surface(*Sphere::radial_direction(P)).HeightM;
            const double Shell = *Terrain::shell_density(P, Land.Radius, H);
            return QuantizeM(Layout.Caves.Carve(Position, Shell));
        }

        Inventory::EResource Material(FVector Position) const
        {
            using namespace Inventory;
            // 天然埋深只看地表起伏。洞壁接近零密度时仍可露出矿脉。
            if (Position.IsZero()) return Stone;
            const FPointM P = ToPointM(Position);
            const auto Ground = Surface(*Sphere::radial_direction(P));
            const double Buried = QuantizeM(Land.Radius + Ground.HeightM - Position.Size());
            if (Ground.SoilDepthM > 0. && Buried < Ground.SoilDepthM) return Soil;
            if (Config.Role == EGHPlanetRole::Hub) return Stone;
            if (Layout.Caves.CopperSeam(Position)) return CopperOre;
            return Veins.Material(P, Buried, Config.CopperMaxGrade);
        }
    };

    TSharedPtr<FHomeTerrain> FHomeTerrain::SelectPlanet(const UWorld& World, const FString& PlanetId,
        int32 DiameterM, uint32 TerrainSeed, const FString& TemplateId, FGHPlanetGeneration& OutGeneration)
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
            auto InitialWorld = MakeShared<FInitialTerrain>(*G, Config);
            TSharedPtr<FHomeTerrain> Field = MakeShareable(new FHomeTerrain(InitialWorld));
            FString Reason = InitialWorld->Build(*Field);
            if (Reason.IsEmpty()) Reason = CheckHomeCandidate(World, *Field, InitialWorld->Layout, Config);
            if (Reason.IsEmpty())
            {
                UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf select id=%s diameter_m=%d seed=%u candidate=%d select_ms=%.3f"),
                    *PlanetId, DiameterM, TerrainSeed, G->Candidate, (FPlatformTime::Seconds() - Start) * 1000.);
                LogForestDistribution(*Field, InitialWorld->Climate);
                OutGeneration = *G;
                return Field;
            }
            UE_LOG(LogTemp, Display, TEXT("%s 拒绝候选 seed=%u diameter_m=%d candidate=%d rule=%s"),
                *PlanetId, TerrainSeed, DiameterM, G->Candidate, *Reason);
        }
        UE_LOG(LogTemp, Error, TEXT("%s 生成失败 seed=%u diameter_m=%d candidates=%d"),
            *PlanetId, TerrainSeed, DiameterM, Config.CandidateLimit);
        return {};
    }

    TSharedPtr<FHomeTerrain> FHomeTerrain::Create(const FGHPlanetGeneration& Generation)
    {
        FGHPlanetTemplateRow Config;
        const auto Local = Describe(Generation.PlanetId, Generation.DiameterM, Generation.TerrainSeed,
            Generation.Candidate, Generation.TemplateId, Config);
        if (!Local || !(*Local == Generation)) return {};
        auto World = MakeShared<FInitialTerrain>(Generation, Config);
        TSharedPtr<FHomeTerrain> Field = MakeShareable(new FHomeTerrain(World));
        return World->Build(*Field).IsEmpty() ? Field : nullptr;
    }

    double FHomeTerrain::Radius() const { return Initial->Land.Radius; }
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
        const auto* SiteGrid = &Initial->Climate.SurfaceGrid();
        if (SiteGrid->directions().size() != 2562)
        {
            // 资源林气候网更密，独立选取四级球网，不依赖不同细分层的编号关系。
            static const auto Grid = Sphere::SphereGrid::build(4);
            if (!Grid) return {};
            SiteGrid = &*Grid;
        }
        const auto Directions = SiteGrid->directions();
        const auto Areas = Sphere::vertex_areas(*SiteGrid, Radius());
        if (!Areas) return {};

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
            Sites.Add({Id, Up * Height, *PlateauArc, Arc, Closest, (*Areas)[Id]});
        }
        return Sites;
    }

    FEnvironment FHomeTerrain::Environment(FVector Direction) const
    {
        FEnvironment Result;
        SurfaceHeight(Direction, &Result);
        return Result;
    }

    double FHomeTerrain::OuterRadius() const
    {
        return FMath::Max(Initial->Land.Shell().outer, EditedRadiusM);
    }

    double FHomeTerrain::SurfaceHeight(FVector Direction, FEnvironment* OutEnvironment) const
    {
        if (OutEnvironment) *OutEnvironment = {};
        const auto Unit = Sphere::radial_direction(ToPointM(Direction));
        return Unit ? Initial->Surface(*Unit, OutEnvironment).HeightM : 0.;
    }

    TConstArrayView<FWaterReach> FHomeTerrain::WaterReaches() const
    {
        return Initial->Climate.WaterReaches();
    }

    void FHomeTerrain::SampleSurfaceGrid(TArray<FVector>& PointsM, TArray<FIntVector>& Faces) const
    {
        const auto& Grid = Initial->Climate.SurfaceGrid();
        PointsM.Reset(int32(Grid.directions().size()));
        Faces.Reset(int32(Grid.triangles().size()));
        for (const auto& Up : Grid.directions())
            PointsM.Add(FromPointM(Up) * (Radius() + Initial->Surface(Up).HeightM));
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
        if (Initial->Layout.Caves.Intersects(Block)) return true;

        auto Min = ToPointM(Block.Min), Max = ToPointM(Block.Max);
        Swap(Min[2], Max[2]); // UE 的 X 对应 -Z，闭区间端点也要反向。
        return Initial->Land.Shell().intersects_box(Min, Max).value_or(true);
    }

    FHomeTerrain FHomeTerrain::GeometrySnapshot(ESurfaceSource Source) const
    {
        FHomeTerrain Field(Initial);
        if (Source != ESurfaceSource::Natural)
        {
            Field.Changes = Changes;
            Field.EditedRadiusM = EditedRadiusM;
            if (Source == ESurfaceSource::Colored)
            {
                Field.Placed = Placed;
                Field.EditedChunks = EditedChunks;
            }
            else
            {
                // 碰撞构网只查哪些块有改动，无需为后台任务复制整份分块格点索引。
                Field.EditedChunks.Reserve(EditedChunks.Num());
                for (const auto& Pair : EditedChunks) Field.EditedChunks.Add(Pair.Key);
            }
        }
        return Field;
    }
}
