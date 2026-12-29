#pragma once

#include "Interaction/GHSite.h"
#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
class AGHPlanetCharacter;
struct FCollisionQueryParams;

namespace GH::Building
{
    // 传 Total 的界面预览同时计数，越界回首项。服务端严格使用请求序号。
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut = nullptr, int32* Total = nullptr);
    EPlacement TraceHandTool(const AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim, FHitResult& Hit);
    EPlacement PlacementFromTrace(GH::Interaction::ESiteResult Result);
    // 单盒选面和多件选目标共用排序。Point 在构件盒局部坐标中。
    struct FStockEdge
    {
        FVector Point;
        double Depth, GapSquared;
        int32 Id = 0;

        bool Before(const FStockEdge& Other) const
        {
            if (Depth != Other.Depth) return Depth < Other.Depth;
            if (GapSquared != Other.GapSquared) return GapSquared < Other.GapSquared;
            return Id < Other.Id;
        }
    };
    TOptional<FStockEdge> ProjectStockEdge(FVector Eye, FVector Aim, FVector Half, double Radius);
    // 端头和侧边的补射必须先命中目标实体，区块由选位射线统一核验。
    bool TrySnapStockSurface(const AGHGalaxyGameState& State, FVector Eye, FVector Aim, double Length,
        const FCollisionQueryParams& Query, const GH::Interaction::FSiteArea& Area, int32& SnapTarget, FHitResult& Hit);
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World);
}
