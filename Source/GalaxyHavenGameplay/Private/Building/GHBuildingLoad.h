#pragma once

namespace GH::Building
{
    // 质量和荷载的共享默认表。模板尺寸在 GHBuildGeometry 中，选位阈值由服务端下发。
    namespace Load
    {
        constexpr double WeightKN = .0098;
        constexpr double WallKg = 560., StoneFactor = 1.5;
        constexpr double PostKN = 16., BeamKN = 20., WallKN = 36.;
        constexpr double MomentKNm = 18., BearingKN = 25.;
        constexpr double MarginCm = 10.;
        constexpr double DeckKg = 800., StairDeckKg = 550., StairsKg = 350.;
        constexpr double DecorKg = 25., FenceKg = 420.;
    }
}
