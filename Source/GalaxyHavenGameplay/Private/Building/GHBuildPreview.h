#pragma once

#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
namespace GH::Planet { enum class EBrushResult; }

namespace GH::Building
{
    // 按方材实际独立接面选取，序号只在当前建筑版本内有效。
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut = nullptr);
    EPlacement PlacementFromTrace(Planet::EBrushResult Result);
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World);
}
