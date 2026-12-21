#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    // 质量和荷载的共享默认表。模板尺寸在 GHBuildGeometry 中，选位阈值由服务端下发。
    namespace Load
    {
        constexpr double WeightKN = .0098;
        constexpr double PostKN = 16., BeamKN = 20.;
        constexpr double MomentKNm = 18., BearingKN = 25.;
        constexpr double MarginCm = 10.;
        constexpr double DeckKg = 800., StairDeckKg = 550., StairsKg = 350.;
        constexpr double DecorKg = 25., FenceKg = 420.;

        // 按显式外接引用扩展受影响的地基集合，不把邻近地基当支撑。
        void ExpandFloors(TSet<int32>& Roots, TConstArrayView<FPiece> Pieces, TConstArrayView<FPiece> Added = {});

        // 仅供试放使用，正式战损结算不构造提示。
        struct FReport
        {
            double Ratio = -1.;
            int32 PartId = 0;
            int32 Level = AutoLevel;
            FText Detail;
        };
        TArray<int32> Check(const TArray<FPiece>& Pieces, const FTransform& Floor,
            const FPiece* Candidate, FLoadRules Rules, FReport* Report);
    }
}
