#pragma once

#include "Building/GHConstruction.h"

namespace GH::Building::Construction
{
    struct FSelection
    {
        EGHBuildRecipe Mode;
        EPart Kind;
        int32 Level;
        int32 Turns;
        FIntPoint End;
    };

    // 先校验格范围再分配构件。服务端永远从射线重建选区。
    EPlacement Expand(const TArray<FPiece>& Parts, const FPiece& Origin, const FSelection& Selection,
        FConstructionPlan& Out);
    EPlacement ConvertDeck(const TArray<FPiece>& Parts, const FPiece& Deck, int32 Turns,
        int32& LastId, FConstructionPlan& Out);
    EPlacement CheckStructure(const TArray<FPiece>& Parts, FConstructionPlan& Out,
        const FGHBuildTuning& Settings, FLoadRules Rules);
}
