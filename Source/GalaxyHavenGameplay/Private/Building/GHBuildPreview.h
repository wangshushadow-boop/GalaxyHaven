#pragma once

#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
namespace GH::Planet { enum class EBrushResult; }

namespace GH::Building
{
    // 传 Total 的界面预览同时计数，越界回首项。服务端严格使用请求序号。
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut = nullptr, int32* Total = nullptr);
    EPlacement PlacementFromTrace(Planet::EBrushResult Result);
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World);
}
