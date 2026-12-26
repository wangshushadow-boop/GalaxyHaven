#pragma once

#include "Building/GHBuildRequest.h"
#include "Building/GHPartShape.h"

class AGHPlanetCharacter;

namespace GH::Building { class FBuildingGrid; }

namespace GH::Building::Module
{
    inline uint8 EncodeRotation(int32 Turns) { return uint8(Turns%4 * 6 + Turns/4); }

    // 接面位于 Upper.Floor 坐标系。Direction 只标记主方向，几何和承载使用真实法线与面积。
    struct FContactPatch
    {
        FVector Center;
        FBox Bounds{ForceInit};
        int32 Direction;
        FVector Normal;
        double Area;
        TArray<FVector,TInlineAllocator<8>> Outline;
    };
    using FContactPatches = TArray<FContactPatch,TInlineAllocator<2>>;
    using FContactGroups = TArray<FContactPatches,TInlineAllocator<1>>;
    void ContactGroups(const FPiece& Lower, const FPiece& Upper, FContactGroups& Out);
    bool IsBroken(const FPiece& Lower, const FPiece& Upper, const FContactPatch& Face);
    // 与未钻损的保留接面求交。没有剩余面积时返回 false。
    bool ClipBrokenFace(const FPiece& Lower, const FPiece& Upper, FGHBrokenFace& Face);
    bool ValidBrokenFace(const FPiece& Lower, const FPiece& Upper, const FGHBrokenFace& Face);
    void ContactFaces(const FPiece& Lower, const FPiece& Upper, FContactPatches& Out);
    bool ContactFace(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction);
    void AutoLink(TConstArrayView<FPiece> Parts, FPiece& Part, TConstArrayView<FPiece> Pending = {},
        const FBuildingGrid* Grid = nullptr);
    void AutoLinkBatch(TConstArrayView<FPiece> Parts, TArrayView<FPiece> Added, const FBuildingGrid* Grid = nullptr);
    void AlignHeading(const FPiece& Anchor, FPiece& Part);
    EPlacement AlignFace(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FIntPoint FaceOffset, FQuat Twist, bool bFreeAlign, bool bManualRotation, FVector* Contact, FSnapGuide* Guide);
    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FIntPoint FaceOffset = FIntPoint::ZeroValue, FQuat Twist = FQuat::Identity, bool bFreeAlign = false,
        bool bManualRotation = false, FVector* Contact = nullptr, FSnapGuide* Guide = nullptr);
    EPlacement Preview(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, const FHitResult& Hit,
        FGHPartSpec Spec, int32 Turns, FPiece& Part, FGHBuildRequest& Request, FText* Hint,
        FQuat Twist = FQuat::Identity, bool bFreeAlign = false, const FBuildingGrid* Grid = nullptr, FSnapGuide* Guide = nullptr);
}
