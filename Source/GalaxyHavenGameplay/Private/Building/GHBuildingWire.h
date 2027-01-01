#pragma once

#include "Building/GHBuildingSync.h"

namespace GH::Building
{
    inline constexpr int32 MaxPacketBytes = 48 * 1024;

    struct FBuildingPacket
    {
        int32 Offset = 0;
        int32 Count = 0;
        TArray<uint8> Bytes;
    };

    struct FBuildingBatch
    {
        int32 Total = 0;
        int32 ExtraParts = 0;
        TSet<int32> Ids;
        TArray<FBuildingPacket> Packets;
    };

    // 只从本连接已确认的基线取材，快照不依赖客户端缓存。
    TSharedRef<FBuildingBatch> EncodeBuildings(int32 Base, int32 Revision,
        TArrayView<FGHPlacedPart> Records, TConstArrayView<FGHPlacedPart> Previous,
        uint32 CoverageCRC = 0);
    bool SaveBuildings(FArchive& Ar, int32 Revision, TArrayView<FGHPlacedPart> Records);
    EPage DecodeBuildings(FInbox& Inbox, int32 Base, int32 Revision,
        const TArray<uint8>& Packet, TConstArrayView<FGHPlacedPart> Previous);
}
