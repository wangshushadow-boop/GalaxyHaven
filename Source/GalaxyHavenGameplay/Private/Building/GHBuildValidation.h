#pragma once

#include "Building/GHBuildGeometry.h"

namespace GH::Building { class FBuildingGrid; struct FPendingParts; struct FStockModel; }
namespace GH::Building::Blueprint { struct FNeighborhood; }

// 单件、批量与组合均对已展开的方材执行同一校验。
namespace GH::Building::Validation
{
    bool ValidPose(const FPieceState& Part, bool bBlueprint = false);
    bool ValidPlacement(const FPieceState& Part, bool bBlueprint = false);
    bool ValidStockEdit(const FPieceState& Old, const FPieceState& Part, double EndTolerance = 0.);

    // 空槽、自引用和重复支撑在设计、施工和同步时一律拒绝。编号范围和现场接触由调用方复核。
    bool ValidSupports(const FPieceState& P, auto Accept)
    {
        TSet<int32,DefaultKeyFuncs<int32>,TInlineSetAllocator<4>> Seen;
        for (int32 I = 0; I < P.SupportCount(); ++I)
        {
            const int32 Id = P.SupportAt(I);
            bool bDuplicate;
            Seen.Add(Id,&bDuplicate);
            if (bDuplicate || Id <= 0 || Id == P.Id || !Accept(Id)) return false;
        }
        return true;
    }

    // 穿插可以形成支撑。查重按成品在世界中的实际位置、尺寸和方向判断。
    bool IsDuplicate(const FPiece& A, const FPiece& B);
    // 按待放置成员返回设计相同的固定件，保留现场战损。无重叠为 nullptr，冲突时整组返回空数组。
    TArray<const FPiece*> MatchExisting(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added,
        const FBuildingGrid* Grid = nullptr, const FPendingParts* Accepted = nullptr,
        const Blueprint::FNeighborhood* Cached = nullptr);
    bool HasDuplicate(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added, int32* Rejected = nullptr);

    // 连通时用 Problem 标出首个过载件。放置和拆除分别决定能否提交。
    EPlacement CheckLoad(TConstArrayView<FPiece> Parts, FLoadRules Rules, int32& Problem,
        TSet<int32>* Unsupported = nullptr);

    // 只检查占位并采样接地，空间可用仍须通过整批结构检查。
    EPlacement CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, TConstArrayView<int32> Retired = {}, FText* Hint = nullptr);

    // 查重和补边只需接触候选，承载仍检查完整影响域。独立输入没有现场索引。
    EPlacement CheckBatch(FStockModel& Model, TArray<int32>& Members, TConstArrayView<int32> Nearby,
        FLoadRules Rules, int32& Rejected, TSet<int32>* Unsupported);
    EPlacement CheckBatch(const TArray<FPiece>& Existing, TConstArrayView<FPiece> Added,
        FLoadRules Rules, int32& Rejected);
}
