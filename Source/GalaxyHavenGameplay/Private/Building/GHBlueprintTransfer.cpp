#include "Building/GHBlueprintTransfer.h"
#include "Building/GHPartShape.h"
#include "Building/GHAssemblyGroups.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Building::Blueprint
{
    bool ArchiveIds(FArchive& Ar, TArray<int32>& Values, int32& Remaining)
    {
        int32 Count = Values.Num();
        Ar << Count;
        if (Count < 0 || Count > Remaining || !HasBytes(Ar,int64(Count)*sizeof(int32))) return false;
        Remaining -= Count;
        if (Ar.IsLoading()) Values.SetNumUninitialized(Count);
        for (auto& Value : Values) Ar << Value;
        return !Ar.IsError();
    }

    ETransfer AppendPage(TArray<uint8>& Buffer, int32 Limit, int32 Length, uint32 Digest, int32 Offset,
        TConstArrayView<uint8> Bytes)
    {
        const auto Reject = [&]()
        {
            Buffer.Empty();
            return ETransfer::Invalid;
        };
        if (Length <= 0 || Length > Limit || Offset < 0 || Offset >= Length || Offset > Buffer.Num() ||
            Offset % PageBytes || Bytes.Num() != FMath::Min(PageBytes,Length-Offset)) return Reject();
        if (Offset < Buffer.Num())
        {
            if (Offset + Bytes.Num() > Buffer.Num() ||
                FMemory::Memcmp(Buffer.GetData()+Offset,Bytes.GetData(),Bytes.Num())) return Reject();
            return ETransfer::More;
        }
        Buffer.Append(Bytes.GetData(),Bytes.Num());
        if (Buffer.Num() < Length) return ETransfer::More;
        return FCrc::MemCrc32(Buffer.GetData(),Buffer.Num()) == Digest ? ETransfer::Complete : Reject();
    }

    // 仅在控制器私有通道上传输冻结的形状及现场映射。保存与读取使用同一份字段表。
    static bool ArchiveSite(FArchive& Ar, FBuildSite& Site)
    {
        uint16 Version = Format, Definitions = Catalog;
        int32 Count = Site.Built.Num();
        Ar << Version << Definitions << Site.Id << Site.Revision << Count;
        if (Ar.IsError() || Version != Format || Definitions != Catalog || !Site.Id.IsValid() ||
            Site.Revision <= 0 || Count < 1 || Count > MaxDesignParts ||
            !HasBytes(Ar,int64(Count)*128)) return false;
        if (Ar.IsLoading()) Site.Built.SetNum(Count);
        int32 Supports = MaxSupportEntries, Paths = MaxPathEntries;
        TSet<int32> Seen;
        int32 Row = 0, Bridges = 0;
        for (auto& P : Site.Built)
        {
            ++Row;
            uint8 Kind = uint8(P.Kind);
            Ar << P.Id << P.FloorId << Kind << P.Floor << P.GridCell << P.FoundationDepth << P.bSnappedRoot
               << P.Slot << P.Level << P.Rotation << P.HostId << P.LinkId << P.Offset << P.WallId << P.bStone
               << P.bDoorFrame << P.bLeftStairs << P.Surface << P.WallDefinitionId;
            P.Kind = EPart(Kind);
            if (Ar.IsError() || !P.Id || (P.Id < 0 && P.Id != -(Seen.Num()+1)) || Seen.Contains(P.Id) || !P.FloorId || !P.Floor.IsValid() ||
                !P.Floor.GetScale3D().Equals(FVector::OneVector) || !FMath::IsFinite(P.FoundationDepth) ||
                !ValidLevel(P.Kind,P.Level) || P.Rotation >= 24 || !ValidSurface(P.Surface, P.bStone) ||
                (P.bStone ? P.WallDefinitionId <= 0 : P.WallDefinitionId != 0)) return false;
            Seen.Add(P.Id);
            switch (P.Kind)
            {
            case EPart::Foundation:
            case EPart::Wall:
            case EPart::Post:
            case EPart::Beam:
            case EPart::Roof:
            case EPart::Deck:
            case EPart::StairDeck:
            case EPart::Stairs:
            case EPart::Decor:
                break;
            case EPart::Module:
                Ar << P.Spec.Shape << P.Spec.Material << P.Spec.Finish << P.LocalCm;
                if (Ar.IsError() || Module::Cost(P.Spec) <= 0 || P.Level ||
                    !ArchiveIds(Ar,P.ExtraSupports,Supports)) return false;
                if (!P.ExtraSupports.IsEmpty())
                {
                    TSet<int32> Attached{P.HostId,P.LinkId};
                    for (int32 Id : P.ExtraSupports)
                    {
                        // 只有本原址内先于当前行的待建件可以使用负号。
                        if (!Id || Id == P.Id || Attached.Contains(Id) || (Id < 0 && !Seen.Contains(Id)))
                            return false;
                        Attached.Add(Id);
                    }
                }
                break;
            default: return false;
            }
            if (P.Kind == EPart::Deck && P.LinkId)
            {
                int32 Near = Site.BridgeSeats.FindRef(Row);
                Ar << Near;
                if (!Near || Near == P.LinkId || Near == P.Id || Near < -Count) return false;
                if (Ar.IsLoading()) Site.BridgeSeats.Add(Row,Near);
                ++Bridges;
            }
            if (!ArchiveIds(Ar,P.AssemblyPath,Paths) || !ValidPath(P.AssemblyPath)) return false;
            bool bMask = !P.Cells.IsEmpty();
            Ar << bMask;
            if (bMask && (P.Kind != EPart::Wall || !ArchiveMask(Ar,P.Cells))) return false;
        }
        return !Ar.IsError() && Bridges == Site.BridgeSeats.Num();
    }

    bool DecodeSite(FBuildSite& Site, const TArray<uint8>& Bytes)
    {
        if (Bytes.IsEmpty() || Bytes.Num() > MaxSiteBytes) return false;
        FBuildSite Next;
        FMemoryReader Reader(Bytes);
        if (!ArchiveSite(Reader, Next) || Reader.Tell() != Bytes.Num() ||
            Next.Id != Site.Id || Next.Revision != Site.Revision) return false;
        Site = MoveTemp(Next);
        return true;
    }

    bool EncodeSite(FBuildSite& Site, TArray<uint8>& Bytes)
    {
        TArray<uint8> Pending;
        FMemoryWriter Writer(Pending);
        if (!ArchiveSite(Writer, Site) || Pending.Num() > MaxSiteBytes) return false;
        Bytes = MoveTemp(Pending);
        return true;
    }

    bool PrepareSite(FBuildSite& Site, TArray<uint8>& Bytes)
    {
        // 付费前按接收方的规则完整试读，正式映射与客户收到的内容一致，不保留现场组件。
        TArray<uint8> Pending;
        if (!EncodeSite(Site,Pending) || !DecodeSite(Site,Pending)) return false;
        Bytes = MoveTemp(Pending);
        return true;
    }
}
