#include "Galaxy/GalaxyMap.h"
#include <iomanip>
#include <iostream>

using namespace GH::Galaxy;

// 输出 UTF-8 JSON。名称和资源均来自游戏内置表，不接受外部字符串。
int main(int argc, char** argv)
{
    if (argc != 3)
    {
        std::cerr << "galaxy_export <seed> <home-count>\n";
        return 1;
    }
    const auto Seed = ParseSeed(argv[1]);
    const auto Homes = ParseSeed(argv[2]);
    if (!Seed || !Homes || *Homes > 4)
    {
        std::cerr << "种子须为 uint32，预览家园数为 0～4。\n";
        return 1;
    }
    auto Map = Generate(*Seed);
    if (!Map)
    {
        std::cerr << "资源星位置不足。\n";
        return 1;
    }
    for (std::uint32_t Id = 1; Id <= *Homes; ++Id)
    {
        if (!TryAddHome(*Map, Id))
        {
            std::cerr << "家园位置不足。\n";
            return 1;
        }
    }

    std::cout << "{\"version\":" << GeneratorVersion << ",\"seed\":" << *Seed
              << R"(,"origin":"C","starter":"A1","units":"normalized XY, +Y up","nodes":[)"
              << std::fixed << std::setprecision(5);
    for (const auto& P : Map->Planets)
    {
        const auto* Type = P.Kind == EKind::Central ? "中央主星" : P.Kind == EKind::Home ? "私人星球" :
            P.Kind == EKind::Frontier ? "边境星球" : "资源星球";
        std::cout << (&P == &Map->Planets.front() ? "\n" : ",\n")
                  << R"({"id":)" << std::quoted(P.Id) << R"(,"name":)" << std::quoted(P.Name)
                  << R"(,"type":)" << std::quoted(Type) << R"(,"arm":)" << std::quoted(P.Arm)
                  << R"(,"resources":)" << std::quoted(P.Resources)
                  << R"(,"x":)" << double(P.X) / DiskRadius << R"(,"y":)" << double(P.Y) / DiskRadius
                  << R"(,"diameterM":)" << P.DiameterM << R"(,"terrainSeed":)" << P.TerrainSeed << '}';
    }
    std::cout << "\n],\"links\":[";
    for (const auto& Link : Map->Routes)
    {
        const auto* Access = Link.Access == EAccess::Free ? "免费" : Link.Access == EAccess::Authorized ? "仅授权" :
            Link.Access == EAccess::Contest ? "报名参战" : "普通";
        std::cout << (&Link == &Map->Routes.front() ? "\n" : ",\n")
                  << R"({"from":)" << std::quoted(Link.From) << R"(,"to":)" << std::quoted(Link.To)
                  << R"(,"bidirectional":true,"access":)" << std::quoted(Access) << '}';
    }
    std::cout << "\n]}\n";
    return std::cout ? 0 : 1;
}
