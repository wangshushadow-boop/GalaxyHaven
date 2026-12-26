#include "Building/GHBuildingWire.h"
#include "Algo/BinarySearch.h"
#include "Misc/Compression.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Building
{
    namespace
    {
        // 小页共用一次确认。最后一页最多另外带 64 条定长记录和 8 KiB 变长字段。
        constexpr int32 BundleBytes = 8192;
        constexpr int32 MaxPacketBytes = 48*1024;

        const FGHPlacedPart* Lookup(TConstArrayView<FGHPlacedPart> Parts, int32 Id)
        {
            const int32 I = Algo::BinarySearchBy(Parts,Id,&FGHPlacedPart::Id);
            return I == INDEX_NONE ? nullptr : &Parts[I];
        }

        // 已放过的同类组件可以作为字段预测值。即使材料、连接或朝向已变，
        // 也逐字段对比真实结果，样本键只影响压缩率，不决定是否相同。
        TMap<int32,int32> FindSamples(TConstArrayView<FGHPlacedPart> Records,
            TConstArrayView<FGHPlacedPart> Previous, TMap<uint32,int32>& Samples)
        {
            TMap<int32,int32> References;
            const int32 Last = Previous.IsEmpty() ? 0 : Previous.Last().Id;
            for (int32 I=0; I<Records.Num();)
            {
                const auto& First = Records[I++];
                if (First.Id<=Last || First.AssemblyPath.IsEmpty() || First.AssemblyPath[0]!=First.Id) continue;
                const int32 Start = I-1;
                uint32 Key = 0;
                for (int32 J=Start; J<Records.Num(); ++J)
                {
                    const auto& P = Records[J];
                    if (P.AssemblyPath.IsEmpty() || P.AssemblyPath[0]!=First.Id || P.Id-First.Id!=J-Start) break;
                    Key = HashCombineFast(Key,uint32(P.Spec.Material)*256+uint32(P.Spec.Shape));
                    I = J+1;
                }
                if (I-Start < 2) continue;
                const int32 Old = Samples.FindRef(Key);
                if (Old > 0 && Old <= Last-(I-Start-1)) References.Add(First.Id,Old);
                if (Samples.Num() >= 128) Samples.Reset();
                Samples.Add(Key,First.Id);
            }
            return References;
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

        // 旧件以原记录为基准，新件共用本页坐标系和上一件的规格，重复组合另外引用旧实例。
        // 字段掩码允许零值、空数组和解除连接显式覆盖旧值。几何保持原精度。
        bool ArchivePage(FArchive& Ar, FGHBuildingPage& Page, TConstArrayView<FGHPlacedPart> Previous,
            const TMap<int32,int32>& References)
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
                int32 SourceId = 0;
                Ar << P.Id;
                if (Ar.IsError() || P.Id<=0) return false;
                const auto* Old = Lookup(Previous,P.Id);
                const FGHPlacedPart* Sample = nullptr;
                // 长路径续片的第一项不是组根。样本已缺失时直接写入实际字段。
                if (Ar.IsSaving() && !Old && !Page.WordOffset && !P.AssemblyPath.IsEmpty())
                {
                    const int32 Root = P.AssemblyPath[0];
                    if (const auto* First = References.Find(Root))
                    {
                        const int64 Id = int64(*First)+P.Id-Root;
                        if (Id>0 && Id<=MAX_int32) Sample = Lookup(Previous,int32(Id));
                        if (Sample) SourceId = Sample->Id;
                    }
                }
                Ar << SourceId;
                if (Ar.IsLoading() && SourceId) Sample = Lookup(Previous,SourceId);
                if (Ar.IsError() || (SourceId && (!Sample || Old))) return false;
                const auto& Prior = I ? Page.Records[I-1] : Empty;
                const auto& Ref = Old ? *Old : Sample ? *Sample : Prior;
                const auto& Frame = Old ? *Old : Prior;
                // 相同组合的主副接点和坐标基准通常只平移了一个编号差。
                const int32 Shift = Sample ? P.Id-SourceId : 0;
                const auto Predict = [Shift](int32 Id)
                {
                    const int64 Next = int64(Id)+Shift;
                    return Id && Next>0 && Next<=MAX_int32 ? int32(Next) : 0;
                };
                const int32 FloorId = Predict(Ref.FloorId);
                const int32 HostId = Predict(Ref.HostId);
                const int32 LinkId = Predict(Ref.LinkId);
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
                if (Ar.IsLoading()) P.Kind = uint8(EPart::Module);
                Field(P.Revision,Page.Revision);
                Field(P.FloorId,FloorId);
                if (Changed(P.Floor.GetLocation()!=Frame.Floor.GetLocation() ||
                    P.Floor.GetRotation()!=Frame.Floor.GetRotation() ||
                    P.Floor.GetScale3D()!=Frame.Floor.GetScale3D())) Ar << P.Floor;
                else if (Ar.IsLoading()) P.Floor = Frame.Floor;
                Field(P.LocalCm,Ref.LocalCm);
                Field(P.SubCm,Ref.SubCm);
                Field(P.Rotation,Ref.Rotation);
                Field(P.Twist,Ref.Twist);
                if (Changed(P.Spec!=Ref.Spec))
                {
                    auto& S = P.Spec;
                    Ar << S.Shape << S.Material << S.Finish << S.StartCm << S.EndCm << S.StartSlope << S.EndSlope;
                }
                else if (Ar.IsLoading()) P.Spec = Ref.Spec;
                Field(P.HostId,HostId);
                Field(P.LinkId,LinkId);
                if (!Ids(P.ExtraSupports,Ref.ExtraSupports) || !Ids(P.AssemblyPath,Frame.AssemblyPath) ||
                    !Ids(P.BrokenSupports,Ref.BrokenSupports)) return false;
                Field(P.Contacts,Ref.Contacts);
                Field(P.GroupId,Ref.GroupId);
                Field(P.bRemoved,Ref.bRemoved);
                Field(P.ModuleDamage,Ref.ModuleDamage);
                if (Changed(P.Drill!=Ref.Drill))
                {
                    Ar << P.Drill.Remaining;
                    if (!List(Ar,P.Drill.Boxes,FGHDrillShape::MaxBoxes,[&](FBox& Box){ Ar << Box; })) return false;
                }
                else if (Ar.IsLoading()) P.Drill = Ref.Drill;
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

    TSharedRef<const FBuildingBatch> EncodeBuildings(int32 Base, int32 Revision,
        TArrayView<FGHPlacedPart> Records, TConstArrayView<FGHPlacedPart> Previous, TMap<uint32,int32>* Samples)
    {
        auto Batch = MakeShared<FBuildingBatch>();
        Batch->Total = Records.Num();
        TMap<int32,int32> References;
        if (Samples) References = FindSamples(Records,Previous,*Samples);
        int32 Limit = PageSize;
#if WITH_DEV_AUTOMATION_TESTS
        FParse::Value(FCommandLine::Get(),TEXT("GHBuildPageSize="),Limit);
        Limit = FMath::Clamp(Limit,1,PageSize);
#endif
        int32 Offset = 0, Word = 0;
        do
        {
            auto& Packet = Batch->Packets.AddDefaulted_GetRef();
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
                verify(ArchivePage(Writer,Page,Previous,References));
            } while (Limit==PageSize && Offset<Records.Num() && Raw.Num()<BundleBytes);

            check(Raw.Num()+4<=MaxPacketBytes);
            // 短消息直接发送。长消息仅在压缩变小时采用压缩结果。
            FMemoryWriter Header(Packet.Bytes);
            int32 Size = 0;
            Header << Size;
            if (Raw.Num() >= 256)
            {
                int64 Bound = 0;
                if (FCompression::CompressMemoryBound(NAME_Zlib,Bound,Raw.Num()) && Bound>0 && Bound<=2*MaxPacketBytes)
                {
                    Packet.Bytes.AddUninitialized(int32(Bound));
                    if (FCompression::CompressMemory(NAME_Zlib,Packet.Bytes.GetData()+4,Bound,Raw.GetData(),Raw.Num(),
                        COMPRESS_BiasSpeed) && Bound<Raw.Num())
                    {
                        Size = Raw.Num();
                        Header.Seek(0);
                        Header << Size;
                        Packet.Bytes.SetNum(4+int32(Bound));
                    }
                }
            }
            if (!Size)
            {
                Packet.Bytes.SetNum(4);
                Packet.Bytes.Append(Raw);
            }
        } while (Offset < Records.Num());
        return Batch;
    }

    EPage DecodeBuildings(FInbox& Inbox, int32 Base, int32 Revision,
        const TArray<uint8>& Packet, TConstArrayView<FGHPlacedPart> Previous)
    {
        if (Packet.Num()<=4 || Packet.Num()>MaxPacketBytes) return EPage::Invalid;
        FMemoryReader Header(Packet);
        int32 Size = 0;
        Header << Size;
        TArray<uint8> Raw;
        if (Size)
        {
            if (Size<=Packet.Num()-4 || Size>MaxPacketBytes) return EPage::Invalid;
            Raw.SetNumUninitialized(Size);
            if (!FCompression::UncompressMemory(NAME_Zlib,Raw.GetData(),Size,Packet.GetData()+4,Packet.Num()-4))
                return EPage::Invalid;
        }
        FMemoryReader Reader(Size ? Raw : Packet);
        if (!Size) Reader.Seek(4);
        EPage Status = EPage::More;
        while (!Reader.AtEnd())
        {
            FGHBuildingPage Page;
            Page.Base = Base;
            Page.Revision = Revision;
            if (Status!=EPage::More || !ArchivePage(Reader,Page,Previous,{})) return EPage::Invalid;
            Status = Inbox.Append(Page);
        }
        return Status;
    }
}
