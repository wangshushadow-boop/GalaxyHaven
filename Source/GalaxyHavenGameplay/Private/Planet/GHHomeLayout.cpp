#include "Planet/GHHomeLayout.h"
#include "Planet/GHLandform.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/planet/slope.hpp>
#include <gametools/planet/path.hpp>
#include <gametools/terrain/field.hpp>
#include <cmath>

namespace GH::Planet
{
    namespace
    {
        namespace MapSphere = gametools::planet;
        namespace RockField = gametools::terrain;
        constexpr double MouthX = 24.;
        constexpr double JunctionX = 16.;
        constexpr double PlateauX = -26.;
        constexpr double RidgeEndY = 42.;
        constexpr double WalkRadius = 3.;
        constexpr double AditRadius = 2.5;

        double Blend(double Distance, double Core, double Fade)
        {
            return *RockField::falloff(FMath::Max(0., Distance - Core), Fade);
        }

        FIntVector Millimeters(FVector P)
        {
            return {int32(std::round(P.X * 1000)), int32(std::round(P.Y * 1000)), int32(std::round(P.Z * 1000))};
        }
    }

    // X 沿台地到矿洞的大圆，Y 沿横向短弧。以山脊中点为原点，在两极也使用同一套布局。
    FVector FHomeLayout::At(double X, double Y, double Height) const
    {
        const FVector Along = Up * std::cos(X / R) + Forward * std::sin(X / R);
        return (Along * std::cos(Y / R) + Side * std::sin(Y / R)) * (R + Height);
    }

    bool FHomeLayout::Place(uint32 Seed, const FLandform& Land, const FGHPlanetTemplateRow& Config)
    {
        // 只在选址时看未塑形的粗地势，后续的排水与通行复核仍读塑形后的地面。
        static const auto Grid = MapSphere::SphereGrid::build(3);
        if (!Grid) return false;
        const auto Vertices = Grid->directions();
        std::vector<double> Heights;
        Heights.reserve(Vertices.size());
        for (const auto& V : Vertices) Heights.push_back(QuantizeM(Land.Height(FromPointM(V))));
        const auto Slopes = MapSphere::vertex_slopes(*Grid, R, Heights);
        if (!Slopes) return false;

        // 在种子落点及一圈邻点中比较预计最大整地量。为山脊和覆岩预留抬升空间。
        const double Ceiling = FMath::Min(2., Land.Relief - Config.RidgeHeightM);
        const auto Level = [&](uint32 I) { return FMath::Clamp(Heights[I], -2., Ceiling); };
        const auto CostMM = [&](uint32 I)
        {
            const double Rise = (*Slopes)[I].max_grade * Config.PlateauRadiusM;
            return FMath::RoundToInt((FMath::Abs(Heights[I] - Level(I)) + Rise) * 1000.);
        };
        const uint32 Start = Galaxy::Sample(Seed, "home/site") % uint32(Vertices.size());
        uint32 Index = Start;
        for (uint32 I : Grid->neighbors(Start))
            if (CostMM(I) < CostMM(Index)) Index = I;
        Base = Level(Index);

        // 下坡朝向台地外侧，反向沿大圆推进到山脊中点。平地或谷底用种子定向。
        const auto& Down = (*Slopes)[Index].downhill;
        const auto Neighbors = Grid->neighbors(Index);
        const auto Next = Down ? Down->neighbor : Neighbors[Galaxy::Sample(Seed, "home/heading") % Neighbors.size()];
        const auto Frame = MapSphere::local_frame(Vertices[Index], Vertices[Next]);
        if (!Frame) return false;
        const FVector Site = FromPointM(Frame->up), Inward = FromPointM(Frame->back);
        const double Angle = -PlateauX / R;
        Up = Site * std::cos(Angle) + Inward * std::sin(Angle);
        Forward = Inward * std::cos(Angle) - Site * std::sin(Angle);
        Side = -FromPointM(Frame->right);
        Sites.Plateau = Site * (R + Base);
        const FVector Out = -Inward;
        Sites.Landing[0] = Sites.Plateau + Out * 4.8 - Side * 1.4;
        Sites.Landing[1] = Sites.Plateau + Out * 4.8 + Side * 1.4;
        // 测试家园保留中央建造空地，工作台在两个落点的操作范围内。
        const double ServiceX = Config.Role == EGHPlanetRole::TestHome ? -2.5 : 1.5;
        Sites.Service = Sites.Plateau + Inward * ServiceX - Side * 4.5;
        Sites.Port = Sites.Plateau + Inward * 1.5 + Side * 4.5;
        return true;
    }

    bool FHomeLayout::Build(uint32 Seed, const FLandform& Land, const FGHPlanetTemplateRow& Config)
    {
        Sites = {};
        Caves = {};
        Trail.Reset();
        MineFloor.Reset();
        R = Land.Radius;
        if (!Place(Seed, Land, Config)) return false;
        if (Config.Role == EGHPlanetRole::Hub) return true;
        // 山口取两侧较低的鞍部，岔口仍对准平硐。转弯提前切角，通路与净空共用折线。
        const double Offset = Config.PassOffsetM + int32(Galaxy::Sample(Seed, "pass/offset") % 5) - 2;
        const auto HeightAt = [&](double X, double Y)
        {
            return QuantizeM(Land.Height(At(X, Y, 0.) / R));
        };
        const double SignY = HeightAt(0., Offset) <= HeightAt(0., -Offset) ? 1. : -1.;
        const double PassY = SignY * Offset;
        const double TurnY = PassY - SignY * 5.;
        Sites.Pass = At(0, PassY, Base);
        Sites.Mouth = At(MouthX, 0, Base);
        Trail = {Sites.Plateau, At(-JunctionX, 0, Base), At(-JunctionX, TurnY, Base),
                 At(-JunctionX + 5., PassY, Base), Sites.Pass, At(JunctionX - 5., PassY, Base),
                 At(JunctionX, TurnY, Base), At(JunctionX, 0, Base), Sites.Mouth};
        Sites.Training = Trail[2];

        // 山腹固定覆盖薄壁，两端沿天然地势偏转，贯通同一条球面脊线。
        const auto Shoulder = [&](double Y)
        {
            const double OffsetX = FMath::Clamp(HeightAt(6., Y) - HeightAt(-6., Y), -6., 6.);
            return ToPointM(At(OffsetX, Y, 0.));
        };
        Ridge[0] = Shoulder(-RidgeEndY);
        Ridge[1] = ToPointM(At(0., -9., 0.));
        Ridge[2] = ToPointM(At(0., 9., 0.));
        Ridge[3] = Shoulder(RidgeEndY);
        const auto Bounds = MapSphere::path_bounds(Ridge, R, Config.RidgeHalfWidthM, {R, R});
        if (!Bounds) return false;
        RidgeBox = FromBoundsM(Bounds->min, Bounds->max);

        // 两条相向平硐在山腹内停下。末端为半球，轴心各退一个半径再加半个壁厚。
        for (int32 I = 0; I < 2; ++I)
        {
            const double Sign = I ? 1. : -1.;
            const FVector Stop = Up * (R + Base + AditRadius) +
                Forward * (Sign * (AditRadius + Config.WallThicknessM * .5));
            AditFloor[I] = Stop - Stop.GetSafeNormal() * AditRadius;
            if (!Caves.Add(ECavePart::Adit, At(Sign * JunctionX, 0, Base + AditRadius), Stop,
                AditRadius, AditRadius, R)) return false;
        }
        return BuildMine(Seed, Config);
    }

    // 可选空间只从主洞后段向外延伸。按三维距离留住台地、薄壁和每段必经地板。
    bool FHomeLayout::ClearsRoute(FVector A, FVector B, double Radius, double PlateauRadius) const
    {
        if (FMath::PointDistToSegment(Sites.Plateau, A, B) <= PlateauRadius + Radius + 3.) return false;
        const auto Clear = [&](FVector P, FVector Q, double Margin)
        {
            FVector U, V;
            FMath::SegmentDistToSegmentSafe(A, B, P, Q, U, V);
            return FVector::DistSquared(U, V) > FMath::Square(Radius + Margin);
        };
        if (!Clear(AditFloor[0], AditFloor[1], 2. * AditRadius)) return false;
        for (const auto& Path : {MakeConstArrayView(Trail), MakeConstArrayView(MineFloor)})
            for (int32 I = 1; I < Path.Num(); ++I)
                if (!Clear(Path[I - 1], Path[I], .1)) return false;
        return true;
    }

    bool FHomeLayout::BuildMine(uint32 Seed, const FGHPlanetTemplateRow& Config)
    {
        // 先定连续的缓降地板，再沿径向抬高轴心。洞口和洞底回到模板半径和原方向。
        Crown = FMath::Min(10., Config.ReliefM - 2.);
        const double Drop = Config.CaveDepthM + Config.CaveRadiusM - Crown;
        EndX = MouthX + FMath::Max(25., Drop * 3.5);
        const int32 N = FMath::CeilToInt((EndX - MouthX) / 4.);
        const uint32 BendKey = Galaxy::Sample(Seed, "mine/bend");
        const double Bend = ((BendKey & 1u) ? 1. : -1.) * (1.5 + .01 * ((BendKey >> 1) % 151));
        const double Amplitude = .55 + .01 * (Galaxy::Sample(Seed, "mine/width") % 41);
        FVector Previous = FVector::ZeroVector;
        double PreviousRadius = Config.CaveRadiusM;
        for (int32 I = 0; I <= N; ++I)
        {
            const double T = double(I) / N;
            const double X = FMath::Lerp(MouthX, EndX, T);
            const double Y = I == N ? 0. : Bend * FMath::Square(std::sin(UE_DOUBLE_PI * T));
            const double Radius = I == N ? Config.CaveRadiusM :
                QuantizeM(Config.CaveRadiusM + Amplitude * std::sin(2. * UE_DOUBLE_PI * T));
            const FVector Floor = At(X, Y, Base - Drop * T);
            const FVector Center = Floor + Floor.GetSafeNormal() * Radius;
            MineFloor.Add(Floor);
            if (I && !Caves.Add(ECavePart::Main, Previous, Center, PreviousRadius, Radius, R)) return false;
            Previous = Center;
            PreviousRadius = Radius;
        }
        Sites.Mine = MineFloor.Last();

        // 洞厅与短支洞各自接到主路。先给倾斜地板留余量，再用山包高度限制球顶。
        const int32 Junction = FMath::CeilToInt32(.72 * N);
        const FVector Floor = MineFloor[Junction], Vertical = Floor.GetSafeNormal();
        const double Headroom = R + Base + Crown - Floor.Size();
        constexpr double FloorMargin = .8;
        const double MaxRadius = (Headroom - FHomeCaves::CoverM - FloorMargin) * .5;
        const double HallRadius = FMath::Min(MaxRadius, Config.CaveRadiusM + 1.6 +
            .01 * (Galaxy::Sample(Seed, "mine/hall") % 81));
        const FVector Hall = Floor + Vertical * (HallRadius + FloorMargin);
        if (ClearsRoute(Hall, Hall, HallRadius, Config.PlateauRadiusM) &&
            !Caves.Add(ECavePart::Chamber, Hall, Hall, HallRadius, HallRadius, R)) return false;

        // 支洞从非矿化侧伸出，略微抬高底板。删去支洞不会改变主路和任务矿带。
        constexpr double BranchRadius = 2.4;
        const double Length = 10. + .01 * (Galaxy::Sample(Seed, "mine/branch") % 401);
        const FVector Away = FVector::CrossProduct(Floor, MineFloor[Junction - 1]).GetSafeNormal();
        const FVector A = Floor + Vertical * (BranchRadius + .45);
        const FVector B = (Floor + Away * Length).GetSafeNormal() * (Floor.Size() + BranchRadius + .75);
        if (ClearsRoute(A, B, BranchRadius, Config.PlateauRadiusM) &&
            !Caves.Add(ECavePart::Branch, A, B, BranchRadius, BranchRadius, R)) return false;
        return true;
    }

    double FHomeLayout::TrailDistance(FVector P) const
    {
        float Best = MAX_flt;
        for (int32 I = 1; I < Trail.Num(); ++I)
            Best = FMath::Min(Best, FMath::PointDistToSegmentSquared(P, Trail[I - 1], Trail[I]));
        return std::sqrt(Best);
    }

    double FHomeLayout::Shape(FVector Unit, double Natural, const FGHPlanetTemplateRow& Config) const
    {
        if (Config.Role == EGHPlanetRole::Hub) return PadHeight(Unit, Natural, Config.PlateauRadiusM);
        // 先排除远离本组地标的方向。地表只沿方向采样，地下材料的埋深也取同一结果。
        const double Z = Unit.Dot(Up);
        const double Lateral = Unit.Dot(Side);
        if (Z <= 0. || FMath::Abs(Lateral) * R > RidgeEndY) return Natural;
        const double X = R * std::atan2(Unit.Dot(Forward), Z);
        if (X < PlateauX - 28. || X > EndX + 18.) return Natural;
        const double AY = R * std::asin(FMath::Abs(Lateral));
        const FVector Ground = Unit * R;

        // 地表路与平硐脚下保留基准高度。山脊只向目标高度混合一次，沿山口逐渐降到路面。
        const double Path = TrailDistance(Unit * (R + Base));
        const double AditFloorDistance = FMath::Max(AY, FMath::Abs(X) - JunctionX);
        double H = FMath::Lerp(Natural, Base, Blend(FMath::Min(Path, AditFloorDistance), WalkRadius, 12.));
        if (RidgeBox.IsInsideOrOn(Ground))
        {
            const auto Hit = MapSphere::closest_on_path(ToPointM(Ground), Ridge, R);
            const double Crest = *RockField::falloff(Hit->distance, Config.RidgeHalfWidthM);
            const double Weight = Crest * Blend(AY, 26., RidgeEndY - 26.) * (1. - Blend(Path, WalkRadius, 7.));
            // 薄壁正上方保留覆岩，向两肩逐渐借用天然起伏，避免整段等高。
            const double Peak = FMath::Lerp(Base + Config.RidgeHeightM, Natural, .2 * FMath::SmoothStep(5., 26., AY));
            H = FMath::Lerp(H, Peak, Weight);
        }

        const double Hill = Blend(AY, 3., 15.) * Blend(X - EndX, 2., 16.);
        H = FMath::Lerp(H, Base + Crown * FMath::SmoothStep(MouthX, MouthX + 12., X),
            Hill * FMath::SmoothStep(MouthX - 5., MouthX, X));
        // 支洞可能伸出原山包。只补足洞厅和支洞上方的两米覆岩，再向周围平滑过渡。
        if (X > MouthX)
        {
            for (const auto& Section : Caves.Sections())
            {
                if (Section.Part != ECavePart::Chamber && Section.Part != ECavePart::Branch) continue;
                if (H < Section.RoofHeight)
                    H = FMath::Lerp(H, Section.RoofHeight, Blend(Section.RoofDistance(Ground), 0., 6.));
            }
        }

        return PadHeight(Unit, H, Config.PlateauRadiusM);
    }

    double FHomeLayout::PadHeight(FVector Unit, double Height, double Radius) const
    {
        // 切平面只延伸到台地外几米，避免在小星球上把长过渡带翘成一圈陡坡。
        const double D2 = FVector::DistSquared(Unit * R, Sites.Plateau.GetSafeNormal() * R);
        if (D2 >= FMath::Square(Radius + 16.)) return Height;
        const double Distance = FMath::Sqrt(D2);
        const double Plane = *MapSphere::tangent_height(ToPointM(Unit), ToPointM(Sites.Plateau), R);
        const double Pad = FMath::Lerp(Base, Plane, Blend(Distance, Radius, 6.));
        return FMath::Lerp(Height, Pad, Blend(Distance, Radius, 16.));
    }

    double FHomeLayout::ProtectionDistance(FVector Unit, double PlateauRadius) const
    {
        // 只在建粗网时查询。按基准球上的地表投影保护整个洞顶，包含平硐之间的薄壁。
        const FVector P = Unit * R;
        const double Pad = FVector::Dist(P, Sites.Plateau.GetSafeNormal() * R) - PlateauRadius;
        if (Trail.IsEmpty()) return Pad;
        const double Road = TrailDistance(Unit * (R + Base)) * R / (R + Base) - 5.;
        const double Wall = FMath::PointDistToSegment(P, AditFloor[0].GetSafeNormal() * R,
            AditFloor[1].GetSafeNormal() * R) - AditRadius;
        double Gap = FMath::Min3(Pad, Road, Wall);
        for (const auto& Section : Caves.Sections()) Gap = FMath::Min(Gap, Section.RoofDistance(P));
        return Gap;
    }

    bool FHomeLayout::Reserved(FVector P, double PlateauRadius) const
    {
        if (FVector::Dist(P, Sites.Plateau) <= PlateauRadius + 3.) return true;
        return !Trail.IsEmpty() && (TrailDistance(P) < 5. || Caves.Intersects(FBox(P, P)));
    }

    uint32 FHomeLayout::Fingerprint(TConstArrayView<FResourceRoute> Routes) const
    {
        uint32 Hash = 0;
        const auto Add = [&Hash](FVector P)
        {
            const FIntVector Key = Millimeters(P);
            Hash = FCrc::MemCrc32(&Key, sizeof(Key), Hash);
        };
        Add(Sites.Plateau);
        for (FVector P : Sites.Landing) Add(P);
        Add(Sites.Service);
        Add(Sites.Port);
        if (Trail.IsEmpty()) return Hash;
        Add(Sites.Training);
        for (FVector P : Trail) Add(P);
        for (auto P : Ridge) Add(FromPointM(P));
        for (const auto& Section : Caves.Sections())
        {
            const int32 Shape[] = {int32(Section.Part), FMath::RoundToInt32(Section.RadiusA * 1000.),
                FMath::RoundToInt32(Section.RadiusB * 1000.)};
            Hash = FCrc::MemCrc32(Shape, sizeof(Shape), Hash);
            Add(Section.A());
            Add(Section.B());
        }
        for (FVector P : MineFloor) Add(P);
        for (const auto& Route : Routes)
        {
            const int32 Info[] = {int32(Route.Kind), Route.PointsM.Num(), Route.TreeIds.Num()};
            Hash = FCrc::MemCrc32(Info, sizeof(Info), Hash);
            for (FVector P : Route.PointsM) Add(P);
            if (!Route.TreeIds.IsEmpty())
                Hash = FCrc::MemCrc32(Route.TreeIds.GetData(), Route.TreeIds.Num() * sizeof(int32), Hash);
        }
        return Hash;
    }

    uint32 FHomeLayout::SampleMaterials(const FHomeTerrain& Field) const
    {
        // 抽查台地下方、各洞段底部和两侧岩壁。几何摘要另行覆盖完整轴线和半径。
        uint32 Hash = 0;
        const auto Probe = [&](FVector P)
        {
            const FIntVector Key(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z));
            const auto Material = Field.MaterialAt(Key);
            Hash = FCrc::MemCrc32(&Key, sizeof(Key), Hash);
            Hash = FCrc::MemCrc32(&Material, sizeof(Material), Hash);
        };
        for (int32 I = 1; I <= 6; ++I) Probe(Sites.Plateau - Sites.Plateau.GetSafeNormal() * I);
        for (const auto& Section : Caves.Sections())
        {
            const FVector Center = (Section.A() + Section.B()) * .5;
            const FVector Vertical = Center.GetSafeNormal();
            const FVector Across = Section.Part == ECavePart::Chamber ? Side : Section.WallDirection();
            const FIntVector Direction = Millimeters(Across);
            Hash = FCrc::MemCrc32(&Direction, sizeof(Direction), Hash);
            Probe(Section.FloorAt(.5) - Vertical * .75);
            for (double Sign : {-1., 1.})
            for (int32 J = -2; J <= 2; ++J)
                Probe(Center + Across * (Sign * (Section.RadiusAt(.5) + .6)) + Vertical * J);
        }
        return Hash;
    }
}
