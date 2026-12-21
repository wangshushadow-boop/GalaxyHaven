#pragma once

#include "Building/GHBlueprintTypes.h"
#include "Misc/Crc.h"

namespace GH::Building::Blueprint
{
    inline constexpr uint16 Format = 5, Catalog = 1;
    inline constexpr int32 PageBytes = 4096;
    inline constexpr int32 MaxUpload = MaxDesignBytes + MaxDesignParts * sizeof(int32) + 17;
    inline constexpr int32 MaxSiteBytes = 192 * 1024;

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
