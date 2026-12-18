#pragma once

#include "Building/GHBlockTypes.h"

namespace GH::Building::Block
{
    // 每个字高 12 位是字编号，低 20 位保存连续 10 格的最终材料，低位对应较小格号。
    constexpr int32 CellsPerWord = 10;
    constexpr int32 MaxWords = Count / CellsPerWord;
    static_assert(Count % CellsPerWord == 0 && MaxWords <= 4096);

    // Before 为空即生成完整快照。清空的字显式发送零材料。解码出错时保留原输出。
    void Pack(TConstArrayView<uint8> Before, TConstArrayView<uint8> After, TArray<uint32>& Data);
    bool Unpack(TConstArrayView<uint8> Before, TConstArrayView<uint32> Data, TArray<uint8>& After);
}
