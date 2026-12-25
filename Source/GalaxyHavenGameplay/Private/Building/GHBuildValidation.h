#pragma once

#include "Building/GHBuildGeometry.h"

// 仅依赖已展开的构件与施工参数，供蓝图、拖建和换板共同使用。
namespace GH::Building::Validation
{
    inline Geometry::FSlotKey Key(const FPiece& P)
    {
        return Geometry::SlotKey(P);
    }

    // 仅比较实体，不包含施工接缝豁免。
    bool Overlaps(const FPiece& A, const FPiece& B, double Skin);

    // Existing 为空时检查 Added 内部，非空时只检查两个集合之间的拼装件碰撞。
    bool ModuleOverlap(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added, double Skin);

    // 按独立的承重域各求解一次，返回首件失稳构件编号，稳定时为零。
    int32 FirstUnstable(TConstArrayView<FPiece> Parts, FLoadRules Rules);

    EPlacement CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, bool bSnap, int32 IgnoreId = 0, TConstArrayView<int32> Retired = {});

    // Existing 只取受影响根的在场静态件。新增件已经持有本次暂定 ID。
    EPlacement CheckBatch(const TArray<FPiece>& Existing, const TArray<FPiece>& Added,
        const FGHBuildTuning& Settings, FLoadRules Rules, int32& Rejected);
}
