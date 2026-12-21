#pragma once

#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
namespace GH::Planet { enum class EBrushResult; }

namespace GH::Building
{
    // 柱脚 A/B 为独立耐久。模块和桥按实际接触的整条支撑边选取。
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, uint8 Index,
        int32& LowerId, FVector* Marker);
    EPlacement PlacementFromTrace(Planet::EBrushResult Result);
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World);
}
