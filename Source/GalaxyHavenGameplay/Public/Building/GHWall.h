#pragma once

#include "CoreMinimal.h"
#include "Building/GHWallSurface.h"

namespace GH::Building { struct FPiece; }

namespace GH::Building::Wall
{
    // 以原墙中心为原点，单位厘米。向左右和上方各预留一块，列沿 +Y、行沿 +Z。
    inline constexpr int32 ChunkSize = 8;
    inline constexpr int32 OriginalColumns = 20;
    inline constexpr int32 OriginalRows = 13;
    inline constexpr int32 OriginalCount = OriginalColumns * OriginalRows;
    inline constexpr int32 Columns = OriginalColumns + 2 * ChunkSize;
    inline constexpr int32 Rows = OriginalRows + ChunkSize;
    inline constexpr int32 Count = Columns * Rows;
    inline constexpr double OriginalWidth = 400.;
    inline constexpr double CellWidth = OriginalWidth / OriginalColumns;
    inline constexpr double CellHeight = 260. / OriginalRows;
    inline constexpr double Thickness = 20.;
    inline constexpr int32 CoverRows = 2;
    static_assert(CoverRows * OriginalColumns <= 64);

    enum class EOpening : uint8 { Free, Door, Window, Round, Arch };
    enum class EStroke : uint8 { Cut, Patch, Line, Fill, Erase };
    GALAXYHAVENGAMEPLAY_API bool Adds(EStroke Stroke);
    GALAXYHAVENGAMEPLAY_API bool InBounds(FVector Point);
    GALAXYHAVENGAMEPLAY_API bool Original(int32 Index);
    GALAXYHAVENGAMEPLAY_API FVector CellCenter(int32 Index);

    struct GALAXYHAVENGAMEPLAY_API FBoxPart
    {
        FVector Center;
        FVector Extent;
    };

    // 空数组表示原始整墙。非空构件应为一片共面相连的实心格，格值只取 0 和 1。
    GALAXYHAVENGAMEPLAY_API bool Valid(const TArray<uint8>& Cells);
    bool IsWhole(const TArray<uint8>& Cells);
    GALAXYHAVENGAMEPLAY_API bool Base(const TArray<uint8>& Cells);
    GALAXYHAVENGAMEPLAY_API bool Top(const TArray<uint8>& Cells);
    GALAXYHAVENGAMEPLAY_API double Fraction(const TArray<uint8>& Cells);
    GALAXYHAVENGAMEPLAY_API FVector Centroid(const TArray<uint8>& Cells);
    // 盒子互不重叠，也可用于检查本次填入的格子。中心和半尺寸都相对原始墙体。
    GALAXYHAVENGAMEPLAY_API TArray<FBoxPart> Boxes(const TArray<uint8>& Cells);

    // 每行二十位。被梁、柱或相邻墙遮挡的顶格不得生成封边。真实上扩格始终优先。
    GALAXYHAVENGAMEPLAY_API uint64 CoverMask(TConstArrayView<FPiece> Pieces, const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API void RefreshCovers(TArray<FPiece>& Pieces, TArray<int32>* Changed = nullptr);
    GALAXYHAVENGAMEPLAY_API TArray<FBoxPart> CoverBoxes(const TArray<uint8>& Cells, uint64 Mask);
    GALAXYHAVENGAMEPLAY_API TArray<FBoxPart> Boxes(const TArray<uint8>& Cells, uint64 Mask);
    bool OwnsCover(const TArray<uint8>& Cells, uint64 Mask, int32 Cell);
    uint64 RealCover(const TArray<uint8>& Cells);
    uint64 CuttableCover(const TArray<uint8>& Cells);

    // Before 为同墙静态片段的并集。切补沿线扫掠，铺设与框选按端点所在格计算。
    // 两端必须在可编辑范围内。补洞只填原墙范围且须连接旧材料。
    // 铺设和框选填充可从地基起笔，此时 Before 是 Count 个零，空数组仍表示整墙。
    // 成功后 Changed 仅标出实际变化格，Components 按最小格号排列。
    // 每个掩码都有 Count 格，清空最后一格时没有剩余片段。拒绝或无变化时保持输出不变。
    GALAXYHAVENGAMEPLAY_API bool Edit(const TArray<uint8>& Before, FVector From, FVector To, EStroke Stroke,
        TArray<uint8>& Changed, TArray<TArray<uint8>>& Components, EOpening Opening = EOpening::Free,
        uint64 Mask = 0);

    // 球心使用原墙局部坐标。闭球与实心格的实际盒体相交即命中。
    bool BlastCell(int32 Index, FVector Center, double LimitSquared);
    bool InBrush(const TArray<uint8>& Before, uint64 Mask, int32 Index, FVector From, FVector To);
    bool Blast(const TArray<uint8>& Before, FVector Center, double Radius, const FWallMaterial& Profile,
        TArray<uint16>& Damage, bool& bCut, TArray<TArray<uint8>>& Components, uint64 Mask = 0);
}
