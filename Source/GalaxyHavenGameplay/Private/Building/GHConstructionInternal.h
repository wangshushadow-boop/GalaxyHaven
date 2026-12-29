#pragma once

#include "Interaction/GHSite.h"
#include "Building/GHConstruction.h"

struct FGHInventorySnapshot;
namespace GH::Building { class FBuildingGrid; struct FPendingParts; }

namespace GH::Building::Construction
{
    // 两端看到的最大构件号不同。旧件沿用真实编号，新件只按本次预览中的相对序号核对。
    inline int32 PreviewId(const TArray<FPiece>& Existing, int32 Id)
    {
        const int32 Last = Existing.IsEmpty() ? 0 : Existing.Last().Id;
        return Id > Last ? Last - Id : Id;
    }

    EPlacement Span(const TArray<FPiece>& Parts, const FGHInventorySnapshot& Bag, FGHBuildRequest& Request,
        const FHitResult& Start, const FHitResult& End, FConstructionPlan& Plan,
        const FBuildingGrid* Grid = nullptr, const GH::Interaction::FSiteArea* Area = nullptr);
    EPlacement CheckCut(const TArray<FPiece>& Parts, FConstructionPlan& Plan, FLoadRules Rules);
    EPlacement CheckStructure(const TArray<FPiece>& Parts, FConstructionPlan& Out,
        FLoadRules Rules, bool bDrag = false, const FPendingParts* Accepted = nullptr);

}
