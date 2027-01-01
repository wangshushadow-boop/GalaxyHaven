#pragma once

#include "Interaction/GHSite.h"
#include "Building/GHBuildRequest.h"
#include "Building/GHConstruction.h"

class AGHGalaxyGameState;
class AGHPlanetCharacter;
struct FCollisionQueryParams;

namespace GH::Building
{
    // 接头和绞盘使用稳定编号。构件通常按序追加，局部清单也可能乱序。
    inline const FPiece* FindPiece(TConstArrayView<FPiece> Parts, int32 Id)
    {
        if (Id <= 0) return nullptr;
        if (Parts.IsValidIndex(Id-1) && Parts[Id-1].Id == Id) return &Parts[Id-1];
        return Parts.FindByPredicate([&](const FPiece& P){ return P.Id == Id; });
    }

    // 传 Total 的界面预览同时计数，越界回首项。服务端严格使用请求序号。
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut = nullptr, int32* Total = nullptr);
    EPlacement TraceHandTool(const AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim, FHitResult& Hit,
        bool bCommit = false);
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
    inline bool ValidPlacementPose(int32 Turns, const FQuat& Twist, EGHBuildPattern Pattern, int32 Layers,
        EGHBuildPattern MaxPattern)
    {
        return Turns >= 0 && Turns < Construction::TurnCount && !Twist.ContainsNaN() && Twist.IsNormalized() &&
            Pattern <= MaxPattern && Layers >= 1 && Layers <= Construction::MaxSide &&
            (Layers == 1 || Pattern == EGHBuildPattern::Volume);
    }
    inline void FillPlacementRay(FGHBuildRequest& R, FVector Eye, FVector Aim, const FGHDragRay& Drag, FVector Hit,
        int32 Turns, const FQuat& Twist, EGHBuildPattern Pattern, int32 Layers)
    {
        R.Eye = Eye;
        R.Aim = Aim;
        R.Drag = Drag;
        R.Hit = Hit;
        R.Turns = uint8(Turns);
        R.Twist = Twist;
        R.Pattern = Pattern;
        R.Layers = Layers;
    }
}
