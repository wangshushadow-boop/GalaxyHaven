#pragma once

#include "Building/GHBuildingState.h"

namespace GH::Building
{
    enum class EApply : uint8 { Applied, Ignored, NeedSnapshot };

    // 同版本必须保留所有构件字段，只有基准变换使用指定容差。
    bool SameRecord(const FGHPlacedPart& A, const FGHPlacedPart& B, double FloorTolerance);

    // 完整快照以 INDEX_NONE 为基线。其余消息只接受紧接当前版本的一整批增量。
    // 成功后按稳定 ID 排序，保留删除记录。忽略或请求补齐时，数据与版本都不变。
    EApply ApplyRecords(TArray<FGHPlacedPart>& Current, int32& CurrentRevision, int32 BaseRevision,
        int32 Revision, TConstArrayView<FGHPlacedPart> Records, TArray<int32>* Updated = nullptr);
}
