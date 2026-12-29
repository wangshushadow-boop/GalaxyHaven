#pragma once

#include "Building/GHBuildingState.h"
#include "Misc/Crc.h"

namespace GH::Building
{
    enum class EApply : uint8 { Applied, Ignored, NeedSnapshot };

    // 同版本必须保留所有构件字段，只有基准变换使用指定容差。
    bool SameRecord(const FGHPlacedPart& A, const FGHPlacedPart& B, double FloorTolerance);

    inline uint32 ExtendCoverageCRC(uint32 CRC, const FGHPlacedPart& Part)
    {
        const int32 Key[] = {Part.Id,Part.Revision};
        return FCrc::MemCrc32(Key,sizeof(Key),CRC);
    }

    // 区域批次按目标记录摘要核对完整性。没有摘要的单次施工只能紧接当前版本。
    // 成功后按稳定 ID 排序，保留删除记录。忽略或请求补齐时，数据与版本都不变。
    EApply ApplyRecords(TArray<FGHPlacedPart>& Current, int32& CurrentRevision, int32 BaseRevision,
        int32 Revision, TConstArrayView<FGHPlacedPart> Records, TArray<int32>* Updated = nullptr,
        TOptional<uint32> CoverageCRC = {});
}
