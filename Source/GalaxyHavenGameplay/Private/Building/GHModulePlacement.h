#pragma once

#include "Building/GHBuildRequest.h"

class AGHPlanetCharacter;
namespace GH::Building { struct FConstructionPlan; }

namespace GH::Building::Module
{
    // 仅复核实体接触，不要求事先存在引用。用于自动搜索或已按端点索引锁定的候选。
    bool ContactFace(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction);
    void AutoLink(TConstArrayView<FPiece> Parts, FPiece& Part, TConstArrayView<FPiece> Pending = {});
    EPlacement Repeat(const TArray<FPiece>& Parts, const FPiece& Origin, FVector Eye, FVector Aim,
        FIntPoint& End, FConstructionPlan& Plan);
    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part);
    EPlacement Preview(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, const FHitResult& Hit,
        FGHPartSpec Spec, int32 Turns, FPiece& Part, FGHBuildRequest& Request);
}
