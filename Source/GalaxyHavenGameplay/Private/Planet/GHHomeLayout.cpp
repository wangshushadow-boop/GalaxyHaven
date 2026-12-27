#include "Planet/GHHomeLayout.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/planet/grid.hpp>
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
        constexpr double AditRadius = 2.5;
        constexpr int32 SeamThicknessMM = 1500;
        constexpr int32 SeamSidePercent = 45;

        double Blend(double Distance, double Core, double Fade)
        {
            return *RockField::falloff(FMath::Max(0., Distance - Core), Fade);
        }

        FIntVector Millimeters(FVector P)
        {
            return {int32(std::round(P.X * 1000)), int32(std::round(P.Y * 1000)), int32(std::round(P.Z * 1000))};
        }
    }

    bool FHomeLayout::FOpening::Finish(double Width)
    {
        Radius = Width;
        const auto Bounds = RockField::brush_bounds(Path(), {Radius, BrushBandM});
        if (!Bounds) return false;
        Box = FromBoundsM(Bounds->min, Bounds->max);
        return true;
    }

    double FHomeLayout::FOpening::Carve(FVector P, double Density) const
    {
        if (!Box.IsInsideOrOn(P)) return Density;
        const auto Hit = RockField::closest_on_path(ToPointM(P), Path());
        return *RockField::apply_brush(Density, Hit->distance, {Radius, BrushBandM}, RockField::Brush::Dig);
    }

    // X 沿台地到矿洞的大圆，Y 沿横向短弧。以山脊中点为原点，在两极也使用同一套布局。
    FVector FHomeLayout::At(double X, double Y, double Height) const
    {
        const FVector Along = Up * std::cos(X / R) + Forward * std::sin(X / R);
        return (Along * std::cos(Y / R) + Side * std::sin(Y / R)) * (R + Height);
    }

    bool FHomeLayout::Build(uint32 Seed, double Radius, const FGHPlanetTemplateRow& Config)
    {
        R = Radius;
        const auto Grid = MapSphere::SphereGrid::build(2);
        if (!Grid) return false;
        const auto Vertices = Grid->directions();
        const uint32 Index = Galaxy::Sample(Seed, "home/site") % uint32(Vertices.size());
        const auto Neighbors = Grid->neighbors(Index);
        const auto Next = Neighbors[Galaxy::Sample(Seed, "home/heading") % Neighbors.size()];
        const auto Frame = MapSphere::local_frame(Vertices[Index], Vertices[Next]);
        if (!Frame) return false;
        Up = FromPointM(Frame->up);
        Forward = -FromPointM(Frame->back);
        Side = FromPointM(Frame->right);
        Base = 1. + .1 * (Galaxy::Sample(Seed, "home/level") % 10);
        PassY = (Galaxy::Sample(Seed, "pass/side") & 1 ? 1. : -1.) *
            (Config.PassOffsetM + int32(Galaxy::Sample(Seed, "pass/offset") % 5) - 2);

        Sites.Plateau = At(-26, 0, Base);
        const FVector Out = FVector::VectorPlaneProject(-Forward, Sites.Plateau.GetSafeNormal()).GetSafeNormal();
        Sites.Landing[0] = Sites.Plateau + Out * 4.8 - Side * 1.4;
        Sites.Landing[1] = Sites.Plateau + Out * 4.8 + Side * 1.4;
        Sites.Pass = At(0, PassY, Base);
        Sites.Mouth = At(MouthX, 0, Base);
        Trail = {Sites.Plateau, At(-JunctionX, 0, Base), At(-JunctionX, PassY, Base),
                 Sites.Pass, At(JunctionX, PassY, Base), At(JunctionX, 0, Base), Sites.Mouth};

        Ridge[0] = ToPointM(At(0, -40, 0));
        Ridge[1] = ToPointM(At(0, 40, 0));
        const auto Bounds = MapSphere::path_bounds(Ridge, R, Config.RidgeHalfWidthM, {R, R});
        if (!Bounds) return false;
        RidgeBox = FromBoundsM(Bounds->min, Bounds->max);

        // 两条相向平硐在山腹内停下。末端为半球，轴心各退一个半径再加半个壁厚。
        for (int32 I = 0; I < 2; ++I)
        {
            const double Sign = I ? 1. : -1.;
            const FVector Stop = Up * (R + Base + AditRadius) +
                Forward * (Sign * (AditRadius + Config.WallThicknessM * .5));
            Adit[I].Axis = {ToPointM(At(Sign * JunctionX, 0, Base + AditRadius)), ToPointM(Stop)};
            if (!Adit[I].Finish(AditRadius)) return false;
        }

        // 山包抬高洞顶，洞道缓降。埋深从山包顶量起，轴线离洞底一个半径。
        Crown = FMath::Min(10., Config.ReliefM - 2.);
        const double Drop = Config.CaveDepthM + Config.CaveRadiusM - Crown;
        EndX = MouthX + FMath::Max(25., Drop * 3.5);
        const int32 N = FMath::CeilToInt((EndX - MouthX) / 4.);
        for (int32 I = 0; I <= N; ++I)
        {
            const double T = double(I) / N;
            const double X = FMath::Lerp(MouthX, EndX, T);
            MineFloor.Add(At(X, 0, Base - Drop * T));
            Cave.Axis.Add(ToPointM(At(X, 0, Base - Drop * T + Config.CaveRadiusM)));
        }
        Sites.Mine = MineFloor.Last();
        return Cave.Finish(Config.CaveRadiusM);
    }

    double FHomeLayout::Shape(FVector Unit, double Natural, const FGHPlanetTemplateRow& Config) const
    {
        // 先排除远离本组地标的方向。地表只沿方向采样，地下材料的埋深也取同一结果。
        const double Z = Unit.Dot(Up);
        if (Z <= 0. || FMath::Abs(Unit.Dot(Side)) * R > 55.) return Natural;
        const double X = R * std::atan2(Unit.Dot(Forward), Z);
        if (X < -50. || X > EndX + 24.) return Natural;
        const double Y = R * std::asin(FMath::Clamp(Unit.Dot(Side), -1., 1.));
        const double AX = FMath::Abs(X), AY = FMath::Abs(Y);

        // 两侧山脚连到山口，矿洞上方留出覆岩。只在通道附近降低天然起伏。
        const double PassDistance = FMath::Abs(Y - PassY);
        const double NearestY = FMath::Clamp(Y, FMath::Min(0., PassY), FMath::Max(0., PassY));
        const double Foot = FMath::Max(FMath::Abs(AX - JunctionX), FMath::Abs(Y - NearestY));
        const double Path = FMath::Min3(Foot, FMath::Max(AX - JunctionX, PassDistance),
            FMath::Max3(AY, -26. - X, X - EndX));
        double H = FMath::Lerp(Natural, Base, Blend(Path, 3., 10.));
        const FVector Ground = Unit * R;
        if (RidgeBox.IsInsideOrOn(Ground))
        {
            const auto Hit = MapSphere::closest_on_path(ToPointM(Ground), Ridge, R);
            const double RidgeWeight = Blend(AY, 29., 11.) * (1. - Blend(PassDistance, 2.5, 8.));
            H += *RockField::falloff(Hit->distance, Config.RidgeHalfWidthM, Config.RidgeHeightM * RidgeWeight);
        }

        const double Hill = Blend(AY, 5., 13.) * Blend(X - EndX, 2., 16.);
        H = FMath::Lerp(H, Base + Crown * FMath::SmoothStep(MouthX, MouthX + 12., X),
            Hill * FMath::SmoothStep(MouthX - 5., MouthX, X));

        const double Flat = Blend(FVector::Dist(Ground, Sites.Plateau.GetSafeNormal() * R), Config.PlateauRadiusM, 8.);
        if (Flat > 0.)
            H = FMath::Lerp(H, *MapSphere::tangent_height(ToPointM(Unit), ToPointM(Sites.Plateau), R), Flat);
        return H;
    }

    bool FHomeLayout::CopperSeam(FVector P) const
    {
        // 矿带贴着一侧洞壁，另一侧仍可见天然岩层。先判实体和埋深，洞内空气绝不计矿。
        if (!Cave.Box.IsInsideOrOn(P) || P.Dot(Side) < Cave.Radius * SeamSidePercent / 100.) return false;
        return RockField::closest_on_path(ToPointM(P), Cave.Path())->distance <= Cave.Radius + SeamThicknessMM * .001;
    }

    bool FHomeLayout::Reserved(FVector P, double PlateauRadius) const
    {
        if (FVector::Dist(P, Sites.Plateau) <= PlateauRadius + 3.) return true;
        for (int32 I = 1; I < Trail.Num(); ++I)
            if (FMath::PointDistToSegment(P, Trail[I - 1], Trail[I]) < 5.) return true;
        return Cave.Box.IsInsideOrOn(P) || Adit[0].Box.IsInsideOrOn(P) || Adit[1].Box.IsInsideOrOn(P);
    }

    uint32 FHomeLayout::Fingerprint(TConstArrayView<FResourceRoute> Routes) const
    {
        uint32 Hash = 0;
        const auto Add = [&Hash](FVector P)
        {
            const FIntVector Key = Millimeters(P);
            Hash = FCrc::MemCrc32(&Key, sizeof(Key), Hash);
        };
        for (FVector P : Sites.Landing) Add(P);
        for (FVector P : Trail) Add(P);
        for (const auto& Branch : Adit)
            for (auto P : Branch.Axis) Add(FromPointM(P));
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
        // 铜矿带由洞道轴线、半径和矿化侧决定。再按固定顺序抽查两侧洞壁、洞底和台地下方。
        const int32 Seam[] = {SeamThicknessMM, SeamSidePercent, int32(Cave.Radius)};
        uint32 Hash = FCrc::MemCrc32(Seam, sizeof(Seam));
        const FIntVector Direction = Millimeters(Side);
        Hash = FCrc::MemCrc32(&Direction, sizeof(Direction), Hash);
        const auto Probe = [&](FVector P)
        {
            const FIntVector Key(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z));
            const auto Material = Field.MaterialAt(Key);
            Hash = FCrc::MemCrc32(&Key, sizeof(Key), Hash);
            Hash = FCrc::MemCrc32(&Material, sizeof(Material), Hash);
        };
        for (int32 I = 1; I <= 6; ++I) Probe(Sites.Plateau - Sites.Plateau.GetSafeNormal() * I);
        for (auto P : Cave.Axis)
        {
            const FVector Center = FromPointM(P);
            const FIntVector Key = Millimeters(Center);
            Hash = FCrc::MemCrc32(&Key, sizeof(Key), Hash);
            Probe(Center - Center.GetSafeNormal() * (Cave.Radius + .75));
            for (double Sign : {-1., 1.})
            for (int32 J = -2; J <= 2; ++J)
                Probe(Center + Side * (Sign * (Cave.Radius + .6)) + Center.GetSafeNormal() * J);
        }
        return Hash;
    }
}
