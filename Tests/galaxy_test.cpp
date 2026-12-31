#include "Galaxy/GalaxyMap.h"
#include <algorithm>
#include <cstdio>
#include <limits>
#include <set>

using namespace GH::Galaxy;

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "galaxy_test.cpp:%d %s\n", __LINE__, #expr); return false; } } while (false)

static bool CheckMap(std::uint32_t Seed)
{
    auto Map = Generate(Seed);
    CHECK(Map && Map == Generate(Seed));
    CHECK(Map->Planets.size() == 26 && Map->Routes.size() == 25);
    const auto& Center = Map->Planets.front();
    CHECK(Center.Kind == EKind::Central && Center.Id == "C" && Center.X == 0 && Center.Y == 0);
    CHECK(Center.DiameterM >= 800 && Center.DiameterM <= 1200);
    for (auto Id : {"", "a1", "A0", "A9", "E1", "D07", "H1", "F1", "c"}) CHECK(!IsPublicSite(Id));
    const auto Public = *Map;
    // 正式目录跳过测试星 H1，星位和地表种子仍按各自编号决定。
    auto Live = Public;
    CHECK(TryAddHome(Live, 2) && TryAddHome(Live, 3));
    CHECK(Live.Planets[26].Id == "H2" && Live.Planets[27].Id == "H3");
    CHECK(Live.Planets[26].TerrainSeed == Sample(Seed, "H2/surface"));
    CHECK(Live.Planets[27].TerrainSeed == Sample(Seed, "H3/surface"));
    CHECK(TryAddHome(*Map, 1));
    CHECK(TryAddHome(*Map, 2));
    CHECK(TryAddHome(*Map, 3));
    CHECK(TryAddHome(*Map, 4));
    CHECK(std::equal(Public.Planets.begin(), Public.Planets.end(), Map->Planets.begin()));
    CHECK(std::equal(Public.Routes.begin(), Public.Routes.end(), Map->Routes.begin()));

    std::set<std::string> Reached{"C"};
    for (std::size_t I = 0; I < Map->Planets.size(); ++I)
    {
        const auto& P = Map->Planets[I];
        CHECK(IsPublicSite(P.Id) == (P.Kind == EKind::Central || P.Kind == EKind::Resource));
        const auto Square = [](std::int64_t V) { return V * V; };
        CHECK(Square(P.X) + Square(P.Y) <= Square(DiskRadius));
        for (std::size_t J = 0; J < I; ++J)
        {
            const auto& Other = Map->Planets[J];
            CHECK(Square(P.X - Other.X) + Square(P.Y - Other.Y) >= Square(MinSeparation));
        }
        if (I == 0)
        {
            continue;
        }
        const auto& Link = Map->Routes[I - 1];
        CHECK(Link.To == P.Id && Reached.contains(Link.From) && Reached.insert(P.Id).second);
        if (I <= 24)
        {
            CHECK(P.Kind == EKind::Resource && P.DiameterM >= 400 && P.DiameterM <= 600);
            CHECK(!P.Resources.empty() && !P.Arm.empty());
            const bool First = (I - 1) % 6 == 0;
            CHECK(Link.Access == (First ? EAccess::Free : EAccess::Normal));
            CHECK(Link.From == (First ? "C" : Map->Planets[I - 1].Id));
        }
        else if (I == 25)
        {
            CHECK(P.Kind == EKind::Frontier && P.Id == FrontierId && P.Id == "F1");
            CHECK(Link.From == CentralId && Link.Access == EAccess::Contest);
            CHECK(P.TerrainSeed == Sample(Seed, "F1/surface") && P.DiameterM >= 400 && P.DiameterM <= 600);
        }
        else
        {
            CHECK(P.Kind == EKind::Home && P.DiameterM >= 160 && P.DiameterM <= 240);
            CHECK(Link.From == "C" && Link.Access == EAccess::Authorized);
        }
    }
    CHECK(Reached.size() == 30 && Map->Routes.size() == 29);
    return true;
}

static bool CheckBoundaries()
{
    CHECK(ParseSeed("0") == 0 && ParseSeed("4294967295") == UINT32_MAX);
    for (const auto* Invalid : {"", "-1", "42x", " 2", "4294967296"})
    {
        CHECK(!ParseSeed(Invalid));
    }
    auto Map = Generate(2026);
    CHECK(Map && Map != Generate(2027));
    CHECK(Map->Planets[0].DiameterM == 1172);
    const auto& First = Map->Planets[1];
    CHECK(First.Id == "A1" && First.Name == "初林" && First.Resources == "木材、金属");
    CHECK(First.X == 19137 && First.Y == 4078 && First.DiameterM == 580);
    CHECK(Map->Planets[2].DiameterM == 535);
    CHECK(SampleDiameter(2026, "A2", 400, 600) == Map->Planets[2].DiameterM);
    CHECK(SampleDiameter(2026, "A2", 500, 500) == 500);
    CHECK(!SampleDiameter(2026, "A2", 0, 1) && !SampleDiameter(2026, "A2", 500, 499));
    for (std::uint32_t Seed = 0; Seed < 10000; ++Seed)
    {
        const auto D = SampleDiameter(Seed, "A3", 501, 510);
        CHECK(D && *D >= 501 && *D <= 510 && D == SampleDiameter(Seed, "A3", 501, 510));
    }
    CHECK(TryAddHome(*Map, 1));
    CHECK(Map->Planets.back().DiameterM == 212);
    const auto Saved = *Map;
    CHECK(!TryAddHome(*Map, 0) && *Map == Saved);
    CHECK(!TryAddHome(*Map, 1) && *Map == Saved);

    // 同一个臂间区域容量有限。放不下时不能遗留孤立星球或航线。
    for (std::uint32_t Id = 5; Id < 1000; Id += 4)
    {
        const auto Before = *Map;
        if (!TryAddHome(*Map, Id))
        {
            CHECK(*Map == Before);
            return true;
        }
    }
    return false;
}

int main()
{
    if (!CheckBoundaries() || !CheckMap(UINT32_MAX))
    {
        return 1;
    }
    for (std::uint32_t Seed = 0; Seed < 10000; ++Seed)
    {
        if (!CheckMap(Seed))
        {
            std::fprintf(stderr, "seed=%u\n", Seed);
            return 1;
        }
    }
    return 0;
}
