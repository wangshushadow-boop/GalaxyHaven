#include "Building/GHBlueprintInternal.h"
#include "Building/GHSpiralSteps.h"
#include "Building/GHBlockTypes.h"

namespace GH::Building::Blueprint
{
    // 预设只组织可逐件拆下的目录成员。零号宿主在落地时由命中面提供。
    FBlueprintDesign Example(int32 Index)
    {
        using S = EGHShape;
        FBlueprintDesign Design;
        const auto Add = [&](S Shape, int32 X, int32 Y, int32 Z, int32 Host = 0, int32 Turn = 0)
        {
            auto& P = Design.Parts.AddDefaulted_GetRef();
            P.Id = Design.Parts.Num();
            P.Kind = EPart::Module;
            P.Spec.Shape = Shape;
            P.Spec.Material = Block::Wood;
            P.LocalCm = FIntVector(X,Y,Z);
            P.HostId = Host;
            P.Rotation = uint8(Turn*6);
            return P.Id;
        };
        switch (Index)
        {
        case 2:
        {
            const auto Sill = Add(S::Parapet,0,-190,65);
            Add(S::Window,0,-190,210,Sill);
            break;
        }
        case 3:
        {
            const auto Floor = Add(S::Tile2,0,170,10);
            Add(S::Rail,0,260,70,Floor);
            break;
        }
        case 4:
        {
            const auto Roof = Add(S::Ramp,-100,0,50);
            Add(S::Ramp,100,0,50,0,2);
            Add(S::Ridge,0,0,110,Roof,1);
            break;
        }
        case 5:
            for (int32 Quadrant = 0; Quadrant < 4; ++Quadrant)
            {
                const int32 X = Quadrant == 0 || Quadrant == 3 ? 100 : -100;
                const int32 Y = Quadrant < 2 ? 100 : -100;
                const int32 WallId = Add(S::ArcWall,X,Y,130,0,Quadrant);
                Add(S::ArcPlate,X,Y,270,WallId,Quadrant);
            }
            break;
        case 6:
        {
            const int32 Floor = Add(S::HalfPlate,0,0,10);
            for (const int32 Sign : {-1,1})
            {
                Add(S::Rail,-100,90*Sign,70,Floor);
                Add(S::Rail,100,90*Sign,70,Floor);
            }
            break;
        }
        case 7: return SpiralSteps();
        default: break;
        }
        return Design;
    }
}
