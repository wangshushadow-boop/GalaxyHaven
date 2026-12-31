#include "Galaxy/GalaxyMap.h"

#include <gametools/math/space.hpp>
#include <gametools/math/range.hpp>
#include <charconv>
#include <cmath>
#include <numbers>
#include <iterator>
#include <utility>

namespace GH::Galaxy
{
    namespace
    {
        struct FArm
        {
            const char* Name;
            const char* Resources;
            const char* Sites[6];
        };

        constexpr FArm Arms[] = {
            {"青森", "木材、金属", {"初林", "苔谷", "松岬", "碧野", "暮杉", "远岚"}},
            {"赤岩", "金属、岩石", {"铜丘", "赤砾", "熔脊", "赭峰", "铁雨", "余烬"}},
            {"霜海", "冰、水晶", {"雪岸", "冰川", "寒泉", "白礁", "雾屿", "极夜"}},
            {"金砂", "砂岩、硅砂", {"沙洲", "琥珀", "金穹", "琉砂", "鸣沙", "晴昼"}}
        };
        constexpr double QuarterTurn = std::numbers::pi / 2;
        constexpr double FirstRadius = 0.215;
        constexpr int MaxAttempts = 32;

        double Jitter(std::uint32_t Seed, const std::string& Key, double Width)
        {
            return (Sample(Seed, Key) * 0x1p-32 - 0.5) * Width;
        }

        FPlanet MakePlanet(std::uint32_t Seed, const std::string& Id, std::string_view Name,
                           EKind Kind, int BaseDiameter, int X, int Y)
        {
            const int Spread = BaseDiameter / 5;
            const int Diameter = *SampleDiameter(Seed, Id, BaseDiameter - Spread, BaseDiameter + Spread);
            return {Id, Name, Kind, {}, {}, X, Y, Diameter, Sample(Seed, Id + "/surface")};
        }

        bool HasSpace(const FMap& Map, int X, int Y)
        {
            for (const auto& Existing : Map.Planets)
            {
                const std::int64_t DX = X - Existing.X;
                const std::int64_t DY = Y - Existing.Y;
                if (DX * DX + DY * DY < std::int64_t{MinSeparation} * MinSeparation)
                {
                    return false;
                }
            }
            return true;
        }

        // 星位满足间距后再同时登记星球和航线。
        bool Place(FMap& Map, FPlanet Planet, FRoute Route, const std::string& Key,
                   double Radius, double Phase, double RadialWidth, double AngularWidth)
        {
            const double Growth = std::tan(24.0 * std::numbers::pi / 180);
            for (int Attempt = 0; Attempt < MaxAttempts; ++Attempt)
            {
                const auto Suffix = std::to_string(Attempt);
                const auto R = Radius + Jitter(Map.Seed, Key + "/r/" + Suffix, RadialWidth);
                const auto Angle = Phase + Jitter(Map.Seed, Key + "/phi/" + Suffix, AngularWidth);
                const auto Point = gametools::math::logarithmic_spiral_at_radius(R, FirstRadius, Growth, Angle);
                if (!Point)
                {
                    return false;
                }
                Planet.X = static_cast<int>(std::lround(Point->x * DiskRadius));
                Planet.Y = static_cast<int>(std::lround(Point->y * DiskRadius));
                if (HasSpace(Map, Planet.X, Planet.Y))
                {
                    Map.Planets.push_back(std::move(Planet));
                    Map.Routes.push_back(std::move(Route));
                    return true;
                }
            }
            return false;
        }
    }

    std::uint32_t Sample(std::uint32_t Seed, std::string_view Key)
    {
        for (unsigned char C : Key)
        {
            Seed = (Seed ^ C) * 16777619u;
        }
        Seed = (Seed ^ (Seed >> 16)) * 0x7feb352du;
        Seed = (Seed ^ (Seed >> 15)) * 0x846ca68bu;
        return Seed ^ (Seed >> 16);
    }

    std::optional<int> SampleDiameter(std::uint32_t Seed, const std::string& Id, int Low, int High)
    {
        if (Low <= 0) return std::nullopt;
        return gametools::math::map_u32(Sample(Seed, Id + "/diameter"), Low, High);
    }

    std::optional<std::uint32_t> ParseSeed(std::string_view Text)
    {
        if (Text.empty())
        {
            return std::nullopt;
        }
        std::uint32_t Seed;
        const auto End = Text.data() + Text.size();
        const auto Result = std::from_chars(Text.data(), End, Seed);
        if (Result.ec != std::errc{} || Result.ptr != End)
        {
            return std::nullopt;
        }
        return Seed;
    }

    bool IsPublicSite(std::string_view Id)
    {
        // 节点编号取自旋臂和星位表，不需要为目录校验生成随机坐标。
        static_assert(std::size(Arms[0].Sites) <= 9);
        return Id == CentralId || (Id.size() == 2 && Id[0] >= 'A' && Id[0] < 'A' + std::ssize(Arms) &&
            Id[1] >= '1' && Id[1] < '1' + std::ssize(Arms[0].Sites));
    }

    std::optional<FMap> Generate(std::uint32_t Seed)
    {
        FMap Map{Seed, {}, {}};
        Map.Planets.push_back(MakePlanet(Seed, CentralId, "银河中心", EKind::Central, 1000, 0, 0));
        for (int Arm = 0; Arm < std::ssize(Arms); ++Arm)
        {
            std::string Previous = CentralId;
            for (int Slot = 0; Slot < std::ssize(Arms[Arm].Sites); ++Slot)
            {
                const std::string Id = std::string(1, static_cast<char>('A' + Arm)) + std::to_string(Slot + 1);
                auto Planet = MakePlanet(Seed, Id, Arms[Arm].Sites[Slot], EKind::Resource, 500, 0, 0);
                Planet.Arm = Arms[Arm].Name;
                Planet.Resources = Arms[Arm].Resources;
                const auto Access = Slot == 0 ? EAccess::Free : EAccess::Normal;
                if (!Place(Map, std::move(Planet), {Previous, Id, Access}, Id,
                           FirstRadius + Slot * 0.139, 0.42 + Arm * QuarterTurn, 0.042, 0.21))
                {
                    return std::nullopt;
                }
                Previous = Id;
            }
        }
        // 在两条旋臂之间布置独立战区。复用星位间距、种子与航线规则，不改变已有星位。
        auto Border = MakePlanet(Seed, FrontierId, "烽火边境", EKind::Frontier, 500, 0, 0);
        Border.Resources = "双人轨道争夺";
        if (!Place(Map, std::move(Border), {CentralId, FrontierId, EAccess::Contest}, FrontierId,
                   0.92, 0.42 + QuarterTurn * 0.5, 0.04, 0.16)) return std::nullopt;
        return Map;
    }

    bool TryAddHome(FMap& Map, std::uint32_t HomeId)
    {
        if (HomeId == 0 || Map.Planets.empty())
        {
            return false;
        }
        const auto Id = "H" + std::to_string(HomeId);
        for (const auto& Planet : Map.Planets)
        {
            if (Planet.Id == Id)
            {
                return false;
            }
        }
        // 家园位于旋臂之间，首个示例保留原型的位置采样键。
        const auto Phase = 0.42 + ((HomeId - 1) % 4 + 0.5) * QuarterTurn;
        return Place(Map, MakePlanet(Map.Seed, Id, "私人家园", EKind::Home, 200, 0, 0),
                     {CentralId, Id, EAccess::Authorized}, HomeId == 1 ? "home" : Id, 0.49, Phase, 0.12, 0.32);
    }
}
