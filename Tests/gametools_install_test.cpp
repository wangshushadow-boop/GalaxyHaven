#include <gametools/building/snap.hpp>
#include <gametools/combat/hit_window.hpp>
#include <gametools/destruction/footprint.hpp>
#include <gametools/voxel/footprint.hpp>
#include <cstdio>

// 直接链接 UE 使用的聚合库，避免只有新头文件、库中却没有对应实现。
int main()
{
    using namespace gametools;
    const combat::HitWindow Window[]{{120, 180}};
    combat::HitSlice Slice[1]{};
    const auto Hit = combat::collect_hit_slices(Window, 300, 100, 140, Slice);
    if (Hit.status != combat::WindowStatus::Success || Hit.count != 1 ||
        Slice[0] != combat::HitSlice{0, 120, 140})
    {
        std::fputs("collect_hit_slices failed\n", stderr);
        return 1;
    }

    const destruction::SupportPoint Feet[]{{-1, 0}, {1, 0}};
    if (!destruction::supports_load(Feet, {0, 1}, 1) || destruction::supports_load(Feet, {0, 2}, 1))
    {
        std::fputs("supports_load failed\n", stderr);
        return 1;
    }

    const building::Socket Wall[]{{{1, 0}, {0, -2, 0}, 1, -2}};
    const building::Socket Base[]{{{2, 0}, {0, 1, 0}, 1, 2}};
    const building::OrientedTemplate Shape[]{{1, 0, Wall}};
    const auto Snap = building::generate_poses(Shape, Base);
    if (Snap.status != building::SocketStatus::Success || Snap.poses.size() != 1 ||
        Snap.poses.front().origin != building::GridPoint{0, 3, 0})
    {
        std::fputs("generate_poses failed\n", stderr);
        return 1;
    }

    const auto Cells = voxel::collect_cells({{-1, -1, -1}, {3, 3, 3}}, {{0, 0, 0}, 1}, 7);
    if (Cells.status != voxel::FootprintStatus::Success || Cells.cells.size() != 7)
    {
        std::fputs("collect_cells failed\n", stderr);
        return 1;
    }
    return 0;
}
