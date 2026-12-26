#pragma once

#include "Building/GHBuildingSync.h"

namespace GH::Building
{
    struct FBuildingPacket
    {
        int32 Offset = 0;
        int32 Count = 0;
        TArray<uint8> Bytes;
    };

    struct FBuildingBatch
    {
        int32 Total = 0;
        TArray<FBuildingPacket> Packets;
    };

    // 只从本连接已确认的基线取材，快照不依赖客户端缓存。
    TSharedRef<const FBuildingBatch> EncodeBuildings(int32 Base, int32 Revision,
        TArrayView<FGHPlacedPart> Records, TConstArrayView<FGHPlacedPart> Previous,
        TMap<uint32,int32>* Samples = nullptr);
    EPage DecodeBuildings(FInbox& Inbox, int32 Base, int32 Revision,
        const TArray<uint8>& Packet, TConstArrayView<FGHPlacedPart> Previous);
}
