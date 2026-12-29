#include "Building/GHBlueprintTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHAssemblyGroups.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHStockSelection.h"
#include "Misc/AutomationTest.h"

namespace GH::Building::Blueprint
{
    // 分开量化上传负载复原和本地展开。传输仅统计可靠页内容，不含网络协议头和等待时间。
    static bool MeasureAssembly(const TArray<uint8>& Encoded, int32 Count)
    {
        constexpr int32 Warmup = 3, Samples = 40;
        TArray<uint8> Wire = Encoded;
        Wire.AddZeroed(FooterBytes); // 普通登记，零个现场成员，基准、建筑和地形版本均为零。
        if (Wire.Num() <= WindowBytes) return false;
        const uint32 Digest = FCrc::MemCrc32(Wire.GetData(),Wire.Num());
        TArray<double> Transfer, Expansion;
        uint64 PeakOutput = 0;
        for (int32 I = -Warmup; I < Samples; ++I)
        {
            TArray<uint8> Buffer;
            FBlueprintDesign Decoded;
            FConstructionPlan Trial;
            FPiece Anchor;
            const double Start = FPlatformTime::Seconds();
            for (int32 At = 0; At < Wire.Num(); At += PageBytes)
            {
                const int32 Size = FMath::Min(PageBytes,Wire.Num()-At);
                const auto Step = AppendPage(Buffer,MaxUpload,Wire.Num(),Digest,At,MakeArrayView(Wire).Slice(At,Size));
                if (Step != (At+Size == Wire.Num() ? ETransfer::Complete : ETransfer::More)) return false;
            }
            if (!DecodeBlueprint(MakeArrayView(Buffer).Left(Encoded.Num()),Decoded)) return false;
            const double Restored = FPlatformTime::Seconds();
            const auto Result = Expand({},Decoded,Anchor,Trial);
            const double Finish = FPlatformTime::Seconds();
            if (Result != EPlacement::Ready || !Trial.BlueprintDraft.IsEmpty() || Trial.Added.Num() != Count ||
                !Trial.Added.Last().ReferencesSupport(Count-1)) return false;
            if (I < 0) continue;
            Transfer.Add((Restored-Start)*1000.);
            Expansion.Add((Finish-Restored)*1000.);
            // 仅报告本次样本中在场的输出数组，不把进程工作集当成算法峰值。
            uint64 Bytes = Buffer.GetAllocatedSize();
            for (const auto* List : {&Decoded.Parts,&Trial.Added,&Trial.BlueprintDraft})
            {
                Bytes += List->GetAllocatedSize();
                for (const auto& P : *List)
                    Bytes += P.AssemblyPath.GetAllocatedSize()+P.ExtraSupports.GetAllocatedSize();
            }
            PeakOutput = FMath::Max(PeakOutput,Bytes);
            // 计时外核对所有分页边界、实例号及接面。末件缺料时前面的件也不可成交。
            if (I == Samples-1)
            {
                if (Buffer != Wire) return false;
                for (int32 J = 0; J < Count; ++J)
                {
                    const auto& Part = Trial.Added[J];
                    if (Part.Id != J+1 || !Part.GroundModule() || Part.Spec != Decoded.Parts[J].Spec ||
                        Part.LocalCm != FIntVector(J*20,0,10) || Part.AssemblyPath.Num() != 1 ||
                        Part.AssemblyPath[0] != 1 || Part.HostId != J || Part.SupportCount() != int32(J!=0)) return false;
                }
                const int32 Slot = Stock::Index(1,EGHShape::Cube);
                TArray<int32> Supply;
                Supply.Init(0,Stock::SlotCount);
                Supply[Slot] = Count-1;
                FConstructionCost Quote;
                Stock::FGroupQuote Group;
                if (Group.Plan(Supply,Trial.Added,Quote) || Supply[Slot] != Count-1 ||
                    Quote.HasCharge()) return false;
                ++Supply[Slot];
                if (!Group.Plan(Supply,Trial.Added,Quote) || Group.Remaining[Slot] || Supply[Slot] != Count ||
                    Quote.Required(Slot) != Count) return false;
            }
        }
        Transfer.Sort();
        Expansion.Sort();
        UE_LOG(LogTemp,Display,TEXT("StockPerf assembly count=%d warmup=%d n=%d median_ms=%.4f p95_ms=%.4f max_ms=%.4f decode_median_ms=%.4f decode_p95_ms=%.4f decode_max_ms=%.4f pages=%d payload_bytes=%d peak_output_bytes=%llu"),
            Count,Warmup,Samples,.5*(Expansion[19]+Expansion[20]),Expansion[37],Expansion.Last(),
            .5*(Transfer[19]+Transfer[20]),Transfer[37],Transfer.Last(),
            FMath::DivideAndRoundUp(Wire.Num(),PageBytes),Wire.Num(),PeakOutput);
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyBoundsTest, "GalaxyHaven.GameTools.AssemblyBounds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyBoundsTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Blueprint;
    // 逐根扫描是组合邻域索引的对照。混合地脚、上层、已拆件、外部支撑与微小间隙。
    {
        FPiece Base;
        Base.Kind = EPart::Module;
        Base.Spec.Shape = EGHShape::Cube;
        Base.Spec.Material = 1;
        Base.Floor = FTransform(FRotator(19.,-32.,7.),FVector(200.,300.,14000.));
        Base.Id = Base.FloorId = 1;
        Base.LocalCm = FIntVector(-20,0,10);
        auto Removed = Base;
        Removed.Id = Removed.FloorId = 2;
        Removed.LocalCm.Y = 20;
        Removed.bRemoved = true;
        const TArray<FPiece> Existing{Base,Removed};
        TArray<FPiece> Indexed, Direct;
        for (int32 I = 0; I < 129; ++I)
        {
            auto P = Base;
            P.Id = 3+I;
            P.FloorId = I < 64 ? P.Id : 3;
            P.LocalCm = FIntVector(I%8*20,I/8%8*20,10+I/64*20);
            if (I == 128) P.SubCm.Z = .3;
            Indexed.Add(P);
            Module::AutoLink(Existing,P,Direct);
            Direct.Add(P);
        }
        Module::AutoLinkBatch(Existing,Indexed);
        for (int32 I = 0; I < Indexed.Num(); ++I)
            if (!TestTrue(TEXT("批量索引和逐件扫描的主副接面、额外支点顺序全相同"),
                Indexed[I].HostId == Direct[I].HostId && Indexed[I].LinkId == Direct[I].LinkId &&
                Indexed[I].ExtraSupports == Direct[I].ExtraSupports)) return false;
        TestTrue(TEXT("不会错连已拆外部件和留缝末件"),Indexed[0].HostId == 1 &&
            !Indexed[8].ReferencesSupport(2) && !Indexed.Last().SupportCount());
        auto Refit = Base;
        Refit.Id = Refit.FloorId = 3;
        Refit.LocalCm.X = 0;
        TMap<int32,int32> Excluded;
        Excluded.Add(Base.Id,0);
        Module::AutoLinkBatch(Existing,MakeArrayView(&Refit,1),nullptr,&Excluded);
        TestTrue(TEXT("单件改建抬起选区，不借原位置承重，也不修改现场"),
            !Refit.SupportCount() && Existing[0].Fixed());
    }
    FBlueprintDesign Design, ReadBack;
    TArray<uint8> Data;
    constexpr int32 Members = 1024;
    for (int32 N : {128,129,191,255,256,512,513,Members})
    {
        for (int32 I = Design.Parts.Num(); I < N; ++I)
        {
            auto& P = Design.Parts.AddDefaulted_GetRef();
            P.Id = I+1;
            P.HostId = I;
            P.Kind = EPart::Module;
            P.Spec.Shape = EGHShape::Cube;
            P.Spec.Material = 1;
            P.Spec.Finish = I%2;
            P.LocalCm = FIntVector(I*20,0,10);
        }
        if (!TestTrue(TEXT("无根拼装超过字节编号仍保留成员、内部引用与形状"),
            EncodeBlueprint(Design,Data) && Data.Num() == 12+BasePartBytes*N &&
            DecodeBlueprint(Data,ReadBack) && ReadBack.Parts.Num() == N &&
            ReadBack.Parts.Last().HostId == N-1 && ReadBack.Parts.Last().Spec == Design.Parts.Last().Spec &&
            ReadBack.Parts.Last().LocalCm == FIntVector((N-1)*20,0,10))) return false;
        if ((N == 128 || N == 129 || N == Members) &&
            !TestTrue(TEXT("可靠分页完整复原并一次展开所有成员"),MeasureAssembly(Data,N))) return false;
    }
    // 单个成员走过超过 16 位的父链。输入小、嵌套很深，读取时不能递归或给每组复制完整路径。
    {
        FBlueprintDesign Deep;
        Deep.Parts.Add(Design.Parts[0]);
        for (int32 I = 0; I <= MAX_uint16; ++I) Deep.Groups.Add(FAssemblyGroup{I,{}});
        Deep.Groups.Last().Members.Add(1);
        TArray<uint8> Bytes;
        FBlueprintDesign Restored;
        if (!TestTrue(TEXT("深层组合突破原容量和组号范围"),
            EncodeBlueprint(Deep,Bytes) && Bytes.Num() > 128*1024 && DecodeBlueprint(Bytes,Restored) &&
            Restored.Groups == Deep.Groups)) return false;
        AssignGroups(Restored,1,Restored.Parts);
        if (!TestTrue(TEXT("任意层数的父路径均可恢复"),
            Restored.Parts[0].AssemblyPath.Num() == Deep.Groups.Num()+1 &&
            Restored.Parts[0].AssemblyPath.Last() == Deep.Groups.Num())) return false;
        const auto Saved = Bytes;
        Deep.Groups.Last().Parent = Deep.Groups.Num();
        TestTrue(TEXT("深层自引用拒绝，已保存字节不变"),!EncodeBlueprint(Deep,Bytes) && Bytes == Saved);
    }
    for (int32 I = 0; I < 320; ++I) Design.Groups.Add(FAssemblyGroup{I,{}});
    Design.Groups.Last().Members.Add(Members);
    if (!TestTrue(TEXT("动态层级与长链成员共同往返"),
        EncodeBlueprint(Design,Data) && DecodeBlueprint(Data,ReadBack) && ReadBack.Groups == Design.Groups))
        return false;
    Design.Parts[1].HostId = 2;
    TestFalse(TEXT("自依附拒绝"),EncodeBlueprint(Design,Data));
    Design.Parts[1].HostId = 3;
    TestTrue(TEXT("未来成员可构成实体闭环"),EncodeBlueprint(Design,Data));
    Design.Parts[1].HostId = 1;
    auto Corrupt = Data;
    Corrupt[2] ^= 1;
    TestFalse(TEXT("目录不匹配拒绝"), DecodeBlueprint(Corrupt,ReadBack));
    Corrupt = Data;
    Corrupt[0] = 9;
    TestTrue(TEXT("拒绝旧 V9 设计并保留原输出"),
        !DecodeBlueprint(Corrupt,ReadBack) && ReadBack.Parts.Num() == Members && ReadBack.Parts[1].HostId == 1);
    Corrupt = Data;
    // 分配成员前必须核对剩余字节。
    Corrupt.SetNum(8);
    TestFalse(TEXT("内容不足不能按头部分配"),DecodeBlueprint(Corrupt,ReadBack));
    Corrupt = Data;
    FMemory::Memset(Corrupt.GetData()+4,0x7f,sizeof(int32));
    TestFalse(TEXT("伪造超大件数拒绝"),DecodeBlueprint(Corrupt,ReadBack));
    Corrupt = Data;
    Corrupt.Pop();
    TestTrue(TEXT("末件截断保留原输出"),!DecodeBlueprint(Corrupt,ReadBack) && ReadBack.Parts.Num() == Members);
    Corrupt = Data;
    Corrupt.Add(0);
    TestFalse(TEXT("多余尾部拒绝"),DecodeBlueprint(Corrupt,ReadBack));
    TArray<uint8> Buffer;
    const uint32 Checksum = FCrc::MemCrc32(Data.GetData(),Data.Num());
    const auto Append = [&](int32 Offset,uint32 Digest)
    {
        const auto Bytes = MakeArrayView(Data).Slice(Offset,FMath::Min(Data.Num()-Offset,PageBytes));
        return AppendPage(Buffer,MaxDesignBytes,Data.Num(),Digest,Offset,Bytes);
    };
    if (!TestTrue(TEXT("跨窗口、断页、同页重发"),
        Data.Num() > WindowBytes && Append(PageBytes,Checksum) == ETransfer::Invalid && Buffer.IsEmpty() &&
        Append(0,Checksum) == ETransfer::More && Append(0,Checksum) == ETransfer::More &&
        Buffer.Num() == PageBytes)) return false;
    Data[0] ^= 1;
    TestTrue(TEXT("重复页内容不同必须放弃本次上传"),
        Append(0,Checksum) == ETransfer::Invalid && Buffer.IsEmpty());
    Data[0] ^= 1;
    for (const auto Digest : {Checksum^1u,Checksum})
    {
        ETransfer Progress = ETransfer::More;
        for (int32 At = 0; At < Data.Num() && Progress == ETransfer::More; At += PageBytes)
            Progress = Append(At,Digest);
        if (Digest != Checksum)
            TestTrue(TEXT("校验和错误不得发布"),Progress == ETransfer::Invalid && Buffer.IsEmpty());
        else TestTrue(TEXT("跨窗口传输完整，逐字节还原"),
            Progress == ETransfer::Complete && Buffer == Data && DecodeBlueprint(Buffer,ReadBack));
    }
    FPiece Anchor;
    FConstructionPlan Plan;
    if (!TestTrue(TEXT("整体展开上千成员并保留嵌套引用"),
        Expand({},ReadBack,Anchor,Plan) == EPlacement::Ready && Plan.Added.Num() == Members &&
        Plan.Added.Last().AssemblyPath.Num() == 321)) return false;
    Design.Parts.SetNum(Construction::MaxPieces+1);
    Design.Groups.Reset();
    for (int32 I = Members; I < Design.Parts.Num(); ++I) Design.Parts[I].Kind = EPart::Module;
    TestTrue(TEXT("超过施工上限整笔拒绝，不残留半份计划"),
        Expand({},Design,Anchor,Plan) == EPlacement::Limit && Plan.Added.IsEmpty() && Plan.BlueprintDraft.IsEmpty());
    return true;
}
#endif
