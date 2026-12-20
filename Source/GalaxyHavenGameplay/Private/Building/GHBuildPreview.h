#pragma once

#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
namespace GH::Planet { enum class EBrushResult; }

namespace GH::Building
{
    EPlacement PlacementFromTrace(Planet::EBrushResult Result);
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World);
}
