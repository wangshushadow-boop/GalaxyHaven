#include "Building/GHSpiralSteps.h"
#include "Building/GHBlockTypes.h"

namespace GH::Building
{
    FBlueprintDesign SpiralSteps()
    {
        FBlueprintDesign Design;
        const auto Add = [&](EGHShape Shape, FIntVector Center, int32 Host, bool bTurn = false)
        {
            auto& P = Design.Parts.AddDefaulted_GetRef();
            P.Kind = EPart::Module;
            P.Id = Design.Parts.Num();
            P.HostId = Host;
            P.Spec.Shape = Shape;
            P.Spec.Material = Block::Stone;
            P.LocalCm = Center;
            P.Rotation = bTurn ? 6 : 0;
            return P.Id;
        };

        // 三跑依次沿 +X、+Y、-X 绕行，中心线距轴心 150 cm。每个转角由独立竖杆承重。
        // 首个平台比前一级高 20 cm，另外两个齐平。15 级加这一阶刚好抬高 320 cm。
        int32 Previous = 0;
        int32 Z = 0;
        for (int32 Side = 0; Side < 3; ++Side)
        {
            const FIntVector Forward = Side == 1 ? FIntVector(0,1,0) : FIntVector(1-Side,0,0);
            const FIntVector Outside(Forward.Y*150,-Forward.X*150,0);
            for (int32 I = 0; I < 5; ++I)
            {
                const auto XY = Outside + Forward*(I*40-80);
                // 端面相贴的两级仅共棱，用一米横杆承接下级侧面和上级底面。
                if (Previous)
                    Previous = Add(EGHShape::Bar1,XY-Forward*10+FIntVector(0,0,Z-10),Previous,Side != 1);
                Previous = Add(EGHShape::Step,XY+FIntVector(0,0,Z+10),Previous,Side == 1);
                Z += 20;
            }
            if (!Side) Z += 20;
            const auto At = Outside + Forward*150;
            int32 Support = 0;
            if (Z >= 220) Support = Add(EGHShape::Rod2,At+FIntVector(0,0,100),0);
            if (Z != 220) Support = Add(EGHShape::Rod1,At+FIntVector(0,0,Z-70),Support);
            Previous = Add(EGHShape::Landing,At+FIntVector(0,0,Z-10),Support);
        }
        return Design;
    }
}
