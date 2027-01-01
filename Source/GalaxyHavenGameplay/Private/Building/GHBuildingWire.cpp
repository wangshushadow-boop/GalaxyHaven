#include "Building/GHBuildingWire.h"
#include "Algo/BinarySearch.h"
#include "Misc/Compression.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Building
{
    namespace
    {
        // 小页共用一次确认。双层几何超出常规页时独占一页，仍受同一包长限制。
        constexpr int32 BundleBytes = 8192;
        // 每页绑定整批目标编号与修订的摘要。零长度表示原文。
        constexpr uint16 WireFormat = 2;
        constexpr int32 HeaderBytes = 2*sizeof(uint16) + sizeof(uint32);
        static_assert(MaxPacketBytes <= MAX_uint16);

        const FGHPlacedPart* Lookup(TConstArrayView<FGHPlacedPart> Parts, int32 Id)
        {
            const int32 I = Algo::BinarySearchBy(Parts,Id,&FGHPlacedPart::Id);
            return I == INDEX_NONE ? nullptr : &Parts[I];
        }

        template<class T, class F>
        bool List(FArchive& Ar, TArray<T>& Items, int32 Limit, F Serialize)
        {
            if (Ar.IsSaving() && Items.Num() > Limit) return false;
            uint16 Count = uint16(Items.Num());
            Ar << Count;
            if (Ar.IsError() || Count>Limit) return false;
            if (Ar.IsLoading()) Items.SetNum(Count);
            for (auto& Item : Items) Serialize(Item);
            return !Ar.IsError();
        }

        // 旧件只引用本连接已确认的同一件，新件共用本页上一件的字段。
        // 字段掩码允许零值、空数组和解除连接显式覆盖旧值。几何保持原精度。
        bool ArchivePage(FArchive& Ar, FGHBuildingPage& Page, TConstArrayView<FGHPlacedPart> Previous)
        {
            int32 Count = Page.Records.Num();
            Ar << Page.Offset << Page.Total << Page.WordOffset << Page.WordTotal
               << Page.ContactCRC << Page.FaceCRC << Count;
            if (Ar.IsError() || Count<0 || Count>PageSize) return false;
            if (Ar.IsLoading()) Page.Records.SetNum(Count);
            const FGHPlacedPart Empty{};
            for (int32 I=0; I<Count; ++I)
            {
                auto& P = Page.Records[I];
                // 负号仅表示卸载本地记录，真实拆除仍完整传送 bRemoved 和历史接点。
                int32 Id = P.IsRelease() ? -P.Id : P.Id;
                Ar << Id;
                if (Ar.IsError() || !Id || Id == MIN_int32) return false;
                P.Id = FMath::Abs(Id);
                if (Id < 0) continue;
                const auto* Old = Lookup(Previous,P.Id);
                const auto& Prior = I ? Page.Records[I-1] : Empty;
                const auto& Ref = Old ? *Old : Prior;
                // 编码完成再回填掩码。读写共用字段顺序，避免两份字段表漂移。
                const int64 Header = Ar.Tell();
                uint32 Mask = 0;
                Ar << Mask;
                uint32 Bit = 0;
                const auto Changed = [&](bool Different)
                {
                    const uint32 Flag = 1u << Bit++;
                    if (Ar.IsSaving() && Different) Mask |= Flag;
                    return (Mask & Flag) != 0;
                };
                const auto Field = [&](auto& Value, const auto& Default)
                {
                    if (Changed(Value!=Default)) Ar << Value;
                    else if (Ar.IsLoading()) Value = Default;
                };
                const auto Ids = [&](TArray<int32>& Values, const TArray<int32>& Source)
                {
                    if (Changed(Values!=Source)) return List(Ar,Values,PageWords,[&](int32& Id){ Ar << Id; });
                    if (Source.Num() > PageWords) return false;
                    if (Ar.IsLoading()) Values = Source;
                    return true;
                };
                if (Ar.IsLoading()) P.Kind = EPart::Module;
                Field(P.Revision,Page.Revision);
                Field(P.FloorId,Ref.FloorId);
                if (Changed(P.Floor.GetLocation()!=Ref.Floor.GetLocation() ||
                    P.Floor.GetRotation()!=Ref.Floor.GetRotation() ||
                    P.Floor.GetScale3D()!=Ref.Floor.GetScale3D())) Ar << P.Floor;
                else if (Ar.IsLoading()) P.Floor = Ref.Floor;
                Field(P.LocalCm,Ref.LocalCm);
                Field(P.SubCm,Ref.SubCm);
                Field(P.Rotation,Ref.Rotation);
                Field(P.Twist,Ref.Twist);
                if (Changed(P.Spec!=Ref.Spec))
                {
                    auto& S = P.Spec;
                    Ar << S.Shape << S.Material << S.Finish << S.StartCm << S.EndCm;
                }
                else if (Ar.IsLoading()) P.Spec = Ref.Spec;
                Field(P.HostId,Ref.HostId);
                Field(P.LinkId,Ref.LinkId);
                if (!Ids(P.ExtraSupports,Ref.ExtraSupports) || !Ids(P.AssemblyPath,Ref.AssemblyPath) ||
                    !Ids(P.BrokenSupports,Ref.BrokenSupports)) return false;
                Field(P.Contacts,Ref.Contacts);
                Field(P.GroupId,Ref.GroupId);
                Field(P.bRemoved,Ref.bRemoved);
                Field(P.ModuleDamage,Ref.ModuleDamage);
                const auto Shape = [&](FGHDrillShape& Value, const FGHDrillShape& Source)
                {
                    if (Changed(Value!=Source)) return Value.Serialize(Ar);
                    if (Ar.IsLoading()) Value = Source;
                    return true;
                };
                if (!Shape(P.Drill,Ref.Drill)) return false;
                // 独立一位标记战损。首次破坏常可直接借用旧记录的设计，不必重发一整层。
                if (Changed(P.Undamaged.IsSet()))
                {
                    if (Ar.IsLoading()) P.Undamaged.Emplace();
                    if (!Shape(*P.Undamaged,Ref.DesignShape())) return false;
                }
                else if (Ar.IsLoading()) P.Undamaged.Reset();
                if (Changed(P.BrokenFaces!=Ref.BrokenFaces))
                {
                    if (!List(Ar,P.BrokenFaces,FGHBrokenFace::MaxFaces,[&](FGHBrokenFace& Face)
                        { Ar << Face.LowerId << Face.Direction << Face.Min << Face.Max; })) return false;
                }
                else if (Ar.IsLoading()) P.BrokenFaces = Ref.BrokenFaces;
                if (Ar.IsSaving())
                {
                    const int64 End = Ar.Tell();
                    Ar.Seek(Header);
                    Ar << Mask;
                    Ar.Seek(End);
                }
                else if (Mask>>Bit) return false;
                if (Ar.IsError()) return false;
            }
            return true;
        }
    }

    static bool EncodePackets(int32 Base, int32 Revision, TArrayView<FGHPlacedPart> Records,
        TConstArrayView<FGHPlacedPart> Previous, uint32 CoverageCRC, auto Emit)
    {
        int32 Limit = PageSize;
#if WITH_DEV_AUTOMATION_TESTS
        FParse::Value(FCommandLine::Get(),TEXT("GHBuildPageSize="),Limit);
        Limit = FMath::Clamp(Limit,1,PageSize);
#endif
        int32 Offset = 0, Word = 0;
        do
        {
            FBuildingPacket Packet;
            Packet.Offset = Offset;
            TArray<uint8> Raw;
            FMemoryWriter Writer(Raw);
            do
            {
                FGHBuildingPage Page;
                Page.Base = Base;
                Page.Revision = Revision;
                FillBuildingPage(Page,Records,Limit,Offset,Word);
                Packet.Count += Page.Records.Num();
                verify(ArchivePage(Writer,Page,Previous));
            } while (Limit==PageSize && Offset<Records.Num() && Raw.Num()<BundleBytes);

            check(Raw.Num()+HeaderBytes<=MaxPacketBytes);
            // 短消息直接发送。长消息仅在压缩变小时采用压缩结果。
            FMemoryWriter Header(Packet.Bytes);
            uint16 Size = 0, Format = WireFormat;
            Header << Size << Format << CoverageCRC;
            if (Raw.Num() >= 256)
            {
                int64 Bound = 0;
                if (FCompression::CompressMemoryBound(NAME_Zlib,Bound,Raw.Num()) && Bound>0 && Bound<=2*MaxPacketBytes)
                {
                    Packet.Bytes.AddUninitialized(int32(Bound));
                    if (FCompression::CompressMemory(NAME_Zlib,Packet.Bytes.GetData()+HeaderBytes,Bound,Raw.GetData(),Raw.Num(),
                        COMPRESS_BiasSpeed) && Bound<Raw.Num())
                    {
                        Size = uint16(Raw.Num());
                        Header.Seek(0);
                        Header << Size;
                        Packet.Bytes.SetNum(HeaderBytes+int32(Bound));
                    }
                }
            }
            if (!Size)
            {
                Packet.Bytes.SetNum(HeaderBytes);
                Packet.Bytes.Append(Raw);
            }
            if (!Emit(MoveTemp(Packet))) return false;
        } while (Offset < Records.Num());
        return true;
    }

    TSharedRef<FBuildingBatch> EncodeBuildings(int32 Base, int32 Revision,
        TArrayView<FGHPlacedPart> Records, TConstArrayView<FGHPlacedPart> Previous, uint32 CoverageCRC)
    {
        auto Batch = MakeShared<FBuildingBatch>();
        Batch->Total = Records.Num();
        EncodePackets(Base, Revision, Records, Previous, CoverageCRC, [&](FBuildingPacket&& Packet)
        {
            Batch->Packets.Add(MoveTemp(Packet));
            return true;
        });
        return Batch;
    }

    // 世界存档只暂存一包，写完回填包数。超出存档预算即停，避免额外构造整星的网络批次。
    bool SaveBuildings(FArchive& Ar, int32 Revision, TArrayView<FGHPlacedPart> Records)
    {
        Ar << Revision;
        const int64 Header = Ar.Tell();
        int32 Count = 0;
        Ar << Count;
        if (Ar.IsError() || !EncodePackets(INDEX_NONE, Revision, Records, {}, 0, [&](FBuildingPacket&& Packet)
        {
            Ar << Packet.Bytes;
            ++Count;
            return !Ar.IsError();
        })) return false;
        const int64 End = Ar.Tell();
        Ar.Seek(Header);
        Ar << Count;
        Ar.Seek(End);
        return !Ar.IsError();
    }

    EPage DecodeBuildings(FInbox& Inbox, int32 Base, int32 Revision,
        const TArray<uint8>& Packet, TConstArrayView<FGHPlacedPart> Previous)
    {
        if (Packet.Num()<=HeaderBytes || Packet.Num()>MaxPacketBytes) return EPage::Invalid;
        FMemoryReader Header(Packet);
        uint16 Size = 0, Format = 0;
        uint32 CoverageCRC = 0;
        Header << Size << Format << CoverageCRC;
        if (Format != WireFormat || (Inbox.CoverageCRC && *Inbox.CoverageCRC != CoverageCRC)) return EPage::Invalid;
        Inbox.CoverageCRC = CoverageCRC;
        TArray<uint8> Raw;
        if (Size)
        {
            if (Size<=Packet.Num()-HeaderBytes || Size>MaxPacketBytes-HeaderBytes) return EPage::Invalid;
            Raw.SetNumUninitialized(Size);
            if (!FCompression::UncompressMemory(NAME_Zlib,Raw.GetData(),Size,Packet.GetData()+HeaderBytes,Packet.Num()-HeaderBytes))
                return EPage::Invalid;
        }
        FMemoryReader Reader(Size ? Raw : Packet);
        if (!Size) Reader.Seek(HeaderBytes);
        EPage Status = EPage::More;
        while (!Reader.AtEnd())
        {
            FGHBuildingPage Page;
            Page.Base = Base;
            Page.Revision = Revision;
            if (Status!=EPage::More || !ArchivePage(Reader,Page,Previous)) return EPage::Invalid;
            Status = Inbox.Append(Page);
        }
        return Status;
    }
}
