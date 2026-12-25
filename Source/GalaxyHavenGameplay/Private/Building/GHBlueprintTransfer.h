#pragma once

#include "Building/GHBlueprintTypes.h"
#include "Misc/Crc.h"

namespace GH::Building::Blueprint
{
    inline constexpr uint16 Format = 7, Catalog = 1;
    inline constexpr int32 PageBytes = 4096;
    inline constexpr int32 MaxUpload = MaxDesignBytes + MaxDesignParts * sizeof(int32) + 17;
    inline constexpr int32 MaxSiteBytes = 16 * 1024 * 1024;
    // 一个可靠通道只保留一小批未确认的页。服务端只接收顺序数据。
    inline constexpr int32 WindowBytes = 4 * PageBytes;
    inline bool HasBytes(FArchive& Ar, int64 Bytes)
    {
        return !Ar.IsError() && Bytes >= 0 && (!Ar.IsLoading() || Bytes <= Ar.TotalSize() - Ar.Tell());
    }
    bool ArchiveIds(FArchive& Ar, TArray<int32>& Values, int32& Remaining);
    bool EncodeSite(FBuildSite& Site, TArray<uint8>& Bytes);

    // 只接受连续完整页。可靠 RPC 允许同一页重复，终页校验后才发布。
    enum class ETransfer : uint8 { More, Complete, Invalid };
    ETransfer AppendPage(TArray<uint8>& Buffer, int32 Limit, int32 Length, uint32 Digest, int32 Offset,
        TConstArrayView<uint8> Bytes);
    EPlacement PrepareUpdates(TConstArrayView<FBuildSite> Sites, TConstArrayView<FPiece> Parts,
        const FConstructionPlan& Plan, TArray<FSiteUpdate>& Updates);
    bool PrepareSite(FBuildSite& Site, TArray<uint8>& Bytes);
    bool DecodeSite(FBuildSite& Site, const TArray<uint8>& Bytes);
    bool ArchiveMask(FArchive& Ar, TArray<uint8>& Cells);
}
