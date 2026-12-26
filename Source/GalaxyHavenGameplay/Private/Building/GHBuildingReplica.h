#pragma once

#include "Galaxy/GHGalaxyGameState.h"

namespace GH::Building
{
    enum class EApply : uint8 { Applied, Ignored, NeedSnapshot };

    // 引用校验和客户端碰撞重建必须使用相同的姿态及战损数据。
    FPiece RestorePiece(const FGHPlacedPart& Record);

    // 完整快照以 INDEX_NONE 为基线。其余消息只接受紧接当前版本的一整批增量。
    // 成功后按稳定 ID 排序，保留删除记录。忽略或请求补齐时，数据与版本都不变。
    EApply ApplyRecords(TArray<FGHPlacedPart>& Current, int32& CurrentRevision, int32 BaseRevision,
        int32 Revision, TConstArrayView<FGHPlacedPart> Records, TArray<int32>* Updated = nullptr);
}
