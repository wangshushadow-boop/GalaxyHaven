#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GH::Galaxy
{
    constexpr std::uint32_t DefaultSeed = 2026;
    constexpr int GeneratorVersion = 2;
    inline constexpr char CentralId[] = "C";
    inline constexpr char FrontierId[] = "F1";
    // 整数星图坐标，+Y 向上。与地表米数无关。
    constexpr int DiskRadius = 100000;
    constexpr int MinSeparation = 14000;

    enum class EKind { Central, Resource, Frontier, Home };
    enum class EAccess { Free, Normal, Contest, Authorized };

    struct FPlanet
    {
        std::string Id;
        std::string_view Name;
        EKind Kind;
        std::string_view Arm;
        std::string_view Resources;
        int X;
        int Y;
        int DiameterM;
        std::uint32_t TerrainSeed;

        bool operator==(const FPlanet&) const = default;
    };

    // 全部航线均可双向通行，准入由服务端另行校验。
    struct FRoute
    {
        std::string From;
        std::string To;
        EAccess Access;

        bool operator==(const FRoute&) const = default;
    };

    struct FMap
    {
        std::uint32_t Seed;
        std::vector<FPlanet> Planets;
        std::vector<FRoute> Routes;

        bool operator==(const FMap&) const = default;
    };

    // 用稳定的 ASCII 用途与编号独立取样，不依赖调用顺序。
    [[nodiscard]] std::uint32_t Sample(std::uint32_t Seed, std::string_view Key);
    [[nodiscard]] std::optional<int> SampleDiameter(std::uint32_t Seed, const std::string& Id, int Low, int High);
    [[nodiscard]] std::optional<std::uint32_t> ParseSeed(std::string_view Text);
    // 仅普通公共登陆点。边境星只能报名进入轨道战，不能配置为资源星、家园或货运站。
    [[nodiscard]] bool IsPublicSite(std::string_view Id);
    [[nodiscard]] std::optional<FMap> Generate(std::uint32_t Seed);

    // 在公共星图副本上依次追加获准显示的家园。编号为零、重复或空间不足时不修改星图。
    [[nodiscard]] bool TryAddHome(FMap& Map, std::uint32_t HomeId);
}
