#pragma once

#include "Building/GHBuildRequest.h"
#include "Building/GHPartShape.h"

class AGHPlanetCharacter;

namespace GH::Building { class FBuildingGrid; struct FPendingParts; }
namespace GH::Building::Blueprint { struct FNeighborhood; }

namespace GH::Building::Module
{
    // 接面位于 Upper.Floor 坐标系。Direction 只标记主方向，几何和承载使用真实法线与面积。
    struct FContactPatch
    {
        FVector Center;
        FBox Bounds{ForceInit};
        int32 Direction;
        bool bBroken = false;
        FVector Normal;
        double Area;
        TArray<FVector,TInlineAllocator<8>> Outline;

        bool operator==(const FContactPatch&) const = default;
    };
    using FContactPatches = TArray<FContactPatch,TInlineAllocator<2>>;
    using FContactGroups = TArray<FContactPatches,TInlineAllocator<1>>;
    void ContactGroups(const FPiece& Lower, const FPiece& Upper, FContactGroups& Out);
    // 同一件的地锚和各接头共享本次建图的连通判定。只在实际需要时遍历钻孔余盒。
    struct FContactEnd
    {
        const FPiece& Part;
        TOptional<bool>& bConnected;

        bool Connected() const
        {
            if (!bConnected.IsSet()) bConnected = Part.Connected();
            return bConnected.GetValue();
        }
    };
    // 累加未断接面的实际面积。面积为正时，Center 是 Upper.Floor 中的面积加权中心。
    double ContactArea(FContactEnd Lower, FContactEnd Upper, FVector& Center);
    // 判断几何接面是否存在，保留断口和钻损前的历史边时使用。
    bool HasContactGeometry(const FPiece& Lower, const FPiece& Upper, bool bUndrilled);
    // 与未钻损的保留接面求交。没有剩余面积时返回 false。
    bool ClipBrokenFace(const FPiece& Lower, const FPiece& Upper, FGHBrokenFace& Face);
    bool ValidBrokenFace(const FPiece& Lower, const FPiece& Upper, const FGHBrokenFace& Face);
    bool ContactFace(const FPiece& Lower, const FPiece& Upper);
    void AutoLink(TConstArrayView<FPiece> Parts, FPiece& Part, TConstArrayView<FPiece> Pending = {},
        const FBuildingGrid* Grid = nullptr);
    void AutoLinkBatch(TConstArrayView<FPiece> Parts, TArrayView<FPiece> Added, const FBuildingGrid* Grid = nullptr,
        const TMap<int32,int32>* Excluded = nullptr, const FPendingParts* Accepted = nullptr,
        const Blueprint::FNeighborhood* Cached = nullptr, TConstArrayView<FBox> Bounds = {});
    inline FQuat FaceTwist(const FPiece& Host, int32 Turns, FQuat Twist, bool bFreeAlign, bool bManualRotation)
    {
        // 自动姿态由两端各自从宿主求出。手动转回零度仍按手动姿态放置。
        return !bFreeAlign && !bManualRotation && !Turns ? Orientation(Host).GetNormalized() : Twist;
    }
    inline FVector FaceDelta(int32 Axis, FIntPoint Cm)
    {
        FVector Delta = FVector::ZeroVector;
        Delta[Axis == 0 ? 1 : 0] = Cm.X;
        Delta[Axis == 2 ? 1 : 2] = Cm.Y;
        return Delta;
    }
    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FIntPoint FaceOffset = FIntPoint::ZeroValue, FQuat Twist = FQuat::Identity, bool bFreeAlign = false,
        bool bManualRotation = false, FVector* Contact = nullptr);
    EPlacement Preview(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, const FHitResult& Hit,
        FGHPartSpec Spec, FPiece& Part, FGHBuildRequest& Request, FText* Hint,
        const FBuildingGrid* Grid, TOptional<FVector>& Snap);
}
