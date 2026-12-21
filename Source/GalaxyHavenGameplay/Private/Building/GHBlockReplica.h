#pragma once

#include "Building/GHBlockTypes.h"

namespace GH::Building::Block
{
    // 单段头为带符号段号、载荷字数。零长度明确删除整段。
    // 少量变化发送有序的段内格号和材料，密铺则整段每字四格，空格编码为零。
    constexpr int32 DenseWords = SectionCells / 4;
    constexpr int32 MaxWords = 2 * MaxCells * 3; // 最坏为前后快照每格独占一段
    static_assert(SectionCells % 4 == 0);

    void Pack(TConstArrayView<uint8> Before, TConstArrayView<uint8> After, TArray<uint32>& Data);
    bool Unpack(TConstArrayView<uint8> Before, TConstArrayView<uint32> Data, TArray<uint8>& After);
}
