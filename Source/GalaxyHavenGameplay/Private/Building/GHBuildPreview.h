#pragma once

#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
struct FCollisionQueryParams;
namespace GH::Planet { enum class EBrushResult; }

namespace GH::Building
{
    // 传 Total 的界面预览同时计数，越界回首项。服务端严格使用请求序号。
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut = nullptr, int32* Total = nullptr);
    EPlacement PlacementFromTrace(Planet::EBrushResult Result);
    // 只查询当前场景。命中有效端头才替换原射线结果，区块由 TraceSite 统一核验。
    bool TrySnapStockEnd(const AGHGalaxyGameState& State, FVector Eye, FVector Aim, double Length,
        const FCollisionQueryParams& Query, const FBuildArea& Area, int32& SnapEnd, FHitResult& Hit);
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World);
}
