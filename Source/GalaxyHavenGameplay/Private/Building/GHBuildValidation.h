#pragma once

#include "Building/GHBuildGeometry.h"

namespace GH::Building { class FBuildingGrid; }

// 单件、批量与组合均对已展开的方材副本执行同一校验。
namespace GH::Building::Validation
{
    // 本地姿态必须可由相同原点和旋转在专服及客户端重建。
    bool ValidPlacement(const FPiece& Part);

    // 穿插可以形成支撑。查重按成品在世界中的实际位置、尺寸和方向判断。
    bool Overlaps(const FPiece& A, const FPiece& B, double Skin);
    bool IsDuplicate(const FPiece& A, const FPiece& B);
    // 结果按待放置成员排列，未重合的项为 nullptr。只引用仍固定在场的方材。
    TArray<const FPiece*> MatchExisting(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added,
        const FBuildingGrid* Grid = nullptr);
    bool HasDuplicate(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added, int32* Rejected = nullptr);

    // 连通时用 Problem 标出首个过载件。放置和拆除分别决定能否提交。
    EPlacement CheckLoad(TConstArrayView<FPiece> Parts, FLoadRules Rules, int32& Problem,
        TSet<int32>* Unsupported = nullptr);

    // 只检查占位并采样接地，空间可用仍须通过整批结构检查。
    EPlacement CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, bool bSnap, int32 IgnoreId = 0, TConstArrayView<int32> Retired = {},
        FText* Hint = nullptr);

    // Model 为可直接编辑的受影响结构副本，新增件已持有本次暂定编号。
    EPlacement CheckBatch(TArray<FPiece> Model, const TArray<FPiece>& Added,
        const FGHBuildTuning& Settings, FLoadRules Rules, int32& Rejected, TSet<int32>* Unsupported = nullptr);
}
