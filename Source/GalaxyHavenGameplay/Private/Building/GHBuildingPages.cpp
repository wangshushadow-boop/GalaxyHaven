#include "Building/GHBuildingSync.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHVoxelDrill.h"
#include "Building/GHBlueprintTypes.h"
#include "Misc/Crc.h"

namespace
{
    // 字段差量把正负零视为同一数值，接收端复用旧值时摘要也必须一致。
    template<int32 N>
    uint32 CoordinateDigest(double (&Values)[N], uint32 CRC)
    {
        for (double& Value : Values)
            if (Value == 0.) Value = 0.;
        return FCrc::MemCrc32(Values, sizeof(Values), CRC);
    }

    // 等价四元数统一符号后再计算几何摘要。
    uint32 ShapeDigest(const FGHPlacedPart& P, uint32 CRC)
    {
        const double Sign = P.Twist.W < 0. ? -1.e9 : 1.e9;
        const int64 Rotation[] = {FMath::RoundToInt64(P.Twist.X*Sign), FMath::RoundToInt64(P.Twist.Y*Sign),
            FMath::RoundToInt64(P.Twist.Z*Sign)};
        double Geometry[] = {P.SubCm.X,P.SubCm.Y,P.SubCm.Z,P.Spec.StartCm,P.Spec.EndCm};
        return CoordinateDigest(Geometry,FCrc::MemCrc32(Rotation,sizeof(Rotation),CRC));
    }

    uint32 DrillDigest(const FGHDrillShape& Drill, uint32 CRC)
    {
        double Remaining[] = {Drill.Remaining};
        CRC = CoordinateDigest(Remaining,CRC);
        for (const auto& Box : Drill.Regions())
        {
            double Bounds[] = {Box.Min.X,Box.Min.Y,Box.Min.Z,Box.Max.X,Box.Max.Y,Box.Max.Z};
            CRC = CoordinateDigest(Bounds,CRC);
        }
        return CRC;
    }

    uint32 GeometryDigest(const FGHPlacedPart& P, uint32 CRC)
    {
        // 标明两层几何的边界和表示，跨页片段不能替换另一种表示或混入战损记录。
        const int32 Counts[] = {P.Drill.NumBoxes(),P.Drill.VoxelBytes(),
            P.Undamaged ? P.Undamaged->NumBoxes() : INDEX_NONE,P.Undamaged ? P.Undamaged->VoxelBytes() : 0};
        CRC = DrillDigest(P.Drill,FCrc::MemCrc32(Counts,sizeof(Counts),CRC));
        return P.Undamaged ? DrillDigest(*P.Undamaged,CRC) : CRC;
    }

    // 每片矩形由两个 int32 与六个双精度局部坐标组成，不对结构体填充字节做摘要。
    constexpr int32 FaceWords = 14;
    uint32 FaceDigest(TConstArrayView<FGHBrokenFace> Faces, uint32 CRC = 0)
    {
        for (const auto& Face : Faces)
        {
            const int32 Header[] = {Face.LowerId,Face.Direction};
            CRC = FCrc::MemCrc32(Header,sizeof(Header),CRC);
            double Bounds[] = {Face.Min.X,Face.Min.Y,Face.Min.Z,Face.Max.X,Face.Max.Y,Face.Max.Z};
            CRC = CoordinateDigest(Bounds,CRC);
        }
        return CRC;
    }

    uint32 ContactHeader(const FGHPlacedPart& P, uint32 CRC)
    {
        static_assert(int32(GH::Building::FPieceState::EField::Count) == 21);
        const int32 Fields[] = {P.Id,P.FloorId,P.HostId,P.LinkId,int32(P.Kind),P.Revision,P.GroupId,P.bRemoved,
            P.LocalCm.X,P.LocalCm.Y,P.LocalCm.Z,P.Rotation,int32(P.Spec.Shape),P.Spec.Material,
            P.Spec.Finish,P.Contacts,P.ModuleDamage};
        const auto Origin = P.Floor.GetLocation();
        const auto Rotation = P.Floor.GetRotation();
        const auto Scale = P.Floor.GetScale3D();
        double Frame[] = {Origin.X,Origin.Y,Origin.Z,Rotation.X,Rotation.Y,Rotation.Z,Rotation.W,Scale.X,Scale.Y,Scale.Z};
        CRC = CoordinateDigest(Frame,FCrc::MemCrc32(Fields,sizeof(Fields),CRC));
        return GeometryDigest(P,ShapeDigest(P,CRC));
    }

    uint32 ContactDigest(const FGHBuildingPage& Page)
    {
        uint32 CRC = 0;
        for (const auto& P : Page.Records)
        {
            CRC = ContactHeader(P,CRC);
            const int32 Sizes[] = {Page.Offset,Page.WordOffset,Page.WordTotal,P.AssemblyPath.Num(),
                P.ExtraSupports.Num(),P.BrokenSupports.Num(),P.BrokenFaces.Num()};
            CRC = FCrc::MemCrc32(Sizes,sizeof(Sizes),CRC);
            for (const auto* Values : {&P.AssemblyPath,&P.ExtraSupports,&P.BrokenSupports})
                if (!Values->IsEmpty()) CRC = FCrc::MemCrc32(Values->GetData(),Values->Num()*sizeof(int32),CRC);
            CRC = FaceDigest(P.BrokenFaces,CRC);
        }
        return CRC;
    }

    int32 VariableWords(const FGHPlacedPart& P)
    {
        return P.AssemblyPath.Num()+P.ExtraSupports.Num()+P.BrokenSupports.Num()+
            FaceWords*P.BrokenFaces.Num();
    }

    constexpr int32 BoxWords = 13;
    static_assert(GH::Building::PageWords >= BoxWords*FGHDrillShape::MaxBoxes + FaceWords);

    int32 ShapeWords(const FGHDrillShape& Shape)
    {
        // 体素只传占用位，合并盒是本地碰撞与接触查询用的派生结果。
        const int32 Bytes = Shape.VoxelBytes();
        return Bytes ? FMath::DivideAndRoundUp(Bytes,int32(sizeof(int32))) : BoxWords*Shape.NumBoxes();
    }

    int32 DesignWords(const FGHPlacedPart& P)
    {
        return P.Undamaged ? ShapeWords(*P.Undamaged) : 0;
    }

    int32 BuildingWords(const FGHPlacedPart& P)
    {
        return VariableWords(P) + ShapeWords(P.Drill) + DesignWords(P);
    }

    // 只复制本页区间。先临时移走动态数组，避免深路径每发一页都复制全部剩余内容。
    void FragmentRecord(FGHPlacedPart& Record, FGHPlacedPart& Fragment, int32 Offset, int32 Count)
    {
        auto Path = MoveTemp(Record.AssemblyPath);
        auto Links = MoveTemp(Record.ExtraSupports);
        auto Broken = MoveTemp(Record.BrokenSupports);
        auto Faces = MoveTemp(Record.BrokenFaces);
        Fragment = Record;
        const auto Take = [&](auto& From, auto& To, auto& Original)
        {
            const int32 Start = FMath::Min(Offset,From.Num());
            const int32 N = FMath::Min(Count,From.Num()-Start);
            if (N) To.Append(From.GetData()+Start,N);
            Offset -= Start;
            Count -= N;
            Original = MoveTemp(From);
        };
        Take(Path,Fragment.AssemblyPath,Record.AssemblyPath);
        Take(Links,Fragment.ExtraSupports,Record.ExtraSupports);
        Take(Broken,Fragment.BrokenSupports,Record.BrokenSupports);
        // 断面总在字表后面，每页只发送完整矩形，下页从下一条开始。
        check(Offset % FaceWords == 0);
        Offset /= FaceWords;
        Count /= FaceWords;
        Take(Faces,Fragment.BrokenFaces,Record.BrokenFaces);
    }
}

void GH::Building::FillBuildingPage(FGHBuildingPage& Page, TArrayView<FGHPlacedPart> Outgoing,
    int32 Limit, int32& Offset, int32& WordOffset)
{
    Page.Offset = Offset;
    Page.Total = Outgoing.Num();
    int32 Words = 0;
    while (Offset < Page.Total && Page.Records.Num() < Limit)
    {
        auto& Record = Outgoing[Offset];
        Words += BuildingWords(Record);
        if (Words > PageWords)
        {
            if (!Page.Records.IsEmpty()) break;
            // 双层几何独占一页时只为额外的设计层留空间，接点与断面仍按原预算分片。
            const int32 Budget = PageWords + DesignWords(Record);
            if (Words > Budget)
            {
                const int32 Payload = VariableWords(Record);
                const int32 Room = Budget - (Words - Payload);
                Page.WordTotal = Payload;
                Page.WordOffset = WordOffset;
                Page.FaceCRC = FaceDigest(Record.BrokenFaces);
                const int32 N = FMath::Min(Room, Payload - WordOffset);
                FragmentRecord(Record,Page.Records.AddDefaulted_GetRef(),WordOffset,N);
                const int32 Sent = VariableWords(Page.Records[0]);
                check(Sent > 0 && Sent <= N);
                WordOffset += Sent;
                if (WordOffset == Page.WordTotal)
                {
                    ++Offset;
                    WordOffset = 0;
                }
                break;
            }
        }
        Page.Records.Add(Record);
        ++Offset;
    }
    Page.ContactCRC = ContactDigest(Page);
}

GH::Building::EPage GH::Building::FInbox::Append(const FGHBuildingPage& Page)
{
    const int32 Received = Path.Num()+Supports.Num()+Broken.Num()+FaceWords*Faces.Num();
    if (Page.Offset < 0 || Page.Offset != Records.Num() || Page.Total < Page.Offset ||
        Page.Records.Num() > PageSize || Page.Records.Num() > Page.Total - Page.Offset ||
        (Page.Records.IsEmpty() && Page.Total != 0) || Page.WordOffset != Received)
        return EPage::Invalid;
    const bool bFirst = !Page.Offset && !Received;
    if (!bFirst && (Page.Base != Base || Page.Revision != Revision || Page.Total != Total))
        return EPage::Invalid;
    int32 Words = 0;
    for (const auto& Record : Page.Records)
    {
        if (Record.IsRelease() && !Page.WordTotal && Page.Base != INDEX_NONE) continue;
        if (Record.Kind != EPart::Module ||
            Record.BrokenFaces.Num() > FGHBrokenFace::MaxFaces ||
            !Record.Drill.Valid() || (Record.Undamaged && !Record.Undamaged->Valid())) return EPage::Invalid;
        Words += BuildingWords(Record);
    }
    if (Words > PageWords && (Page.Records.Num() != 1 ||
        Words > PageWords + DesignWords(Page.Records[0]))) return EPage::Invalid;
    if ((!Page.WordTotal && Page.FaceCRC) || Page.ContactCRC != ContactDigest(Page)) return EPage::Invalid;
    if (Page.WordTotal || Received)
    {
        if (Page.Records.Num() != 1 || Page.WordTotal <= Page.WordOffset ||
            Page.WordTotal > MaxPathEntries+2*MaxSupportEntries+
                FaceWords*FGHBrokenFace::MaxFaces) return EPage::Invalid;
        const auto& Record = Page.Records[0];
        const uint32 Stamp = ContactHeader(Record,0);
        if (!VariableWords(Record) || VariableWords(Record) > Page.WordTotal - Received ||
            (Received && (Record.Id != PartId || Page.WordTotal != WordTotal ||
                Stamp != ContactStamp || Page.FaceCRC != FaceCRC)) ||
            (!Supports.IsEmpty() && !Record.AssemblyPath.IsEmpty()) ||
            (!Broken.IsEmpty() && (!Record.AssemblyPath.IsEmpty() ||
                !Record.ExtraSupports.IsEmpty())) ||
            (!Faces.IsEmpty() && VariableWords(Record) != FaceWords*Record.BrokenFaces.Num()) ||
            Record.AssemblyPath.Num()+Path.Num() > MaxPathEntries ||
            Record.ExtraSupports.Num()+Supports.Num() > MaxSupportEntries ||
            Record.BrokenSupports.Num()+Broken.Num() > MaxSupportEntries ||
            Record.BrokenFaces.Num()+Faces.Num() > FGHBrokenFace::MaxFaces) return EPage::Invalid;
        if (Received+VariableWords(Record) == Page.WordTotal &&
            FaceDigest(Record.BrokenFaces,FaceDigest(Faces)) != Page.FaceCRC) return EPage::Invalid;
        PartId = Record.Id;
        FaceCRC = Page.FaceCRC;
        ContactStamp = Stamp;
        WordTotal = Page.WordTotal;
        Path.Append(Record.AssemblyPath);
        Supports.Append(Record.ExtraSupports);
        Broken.Append(Record.BrokenSupports);
        Faces.Append(Record.BrokenFaces);
    }
    if (bFirst)
    {
        Base = Page.Base;
        Revision = Page.Revision;
        Total = Page.Total;
    }
    if (Page.WordTotal)
    {
        if (Received+VariableWords(Page.Records[0]) < WordTotal) return EPage::More;
        auto& Record = Records.Add_GetRef(Page.Records[0]);
        Record.AssemblyPath = MoveTemp(Path);
        Record.ExtraSupports = MoveTemp(Supports);
        Record.BrokenSupports = MoveTemp(Broken);
        Record.BrokenFaces = MoveTemp(Faces);
    }
    else Records.Append(Page.Records);
    return Records.Num() == Total ? EPage::Complete : EPage::More;
}

#if WITH_DEV_AUTOMATION_TESTS
// 三端对照离散的构件归属和接头输入。运动浮点值随物理步变化，不参与摘要。
void GH::Building::TraceBuildingState(TConstArrayView<FGHPlacedPart> Parts, int32 Revision)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync"))) return;
    const bool bCompareTopology = Baseline::Enabled();
    const bool bCompareVoxel = VoxelDrill::Enabled();
    uint32 CRC = 0, PoseCRC = 0, VoxelCRC = 0;
    for (const auto& Part : Parts)
    {
        const int32 Fields[] = {Part.Id, Part.FloorId, Part.Revision, int32(Part.Kind),
            Part.Contacts, Part.GroupId, Part.bRemoved, Part.BrokenSupports.Num()};
        CRC = FCrc::MemCrc32(Fields, sizeof(Fields), CRC);
        // 跨轮比较允许单独复核世界姿态。基线模式把连接和组路径也放入严格对照的离散摘要。
        if (bCompareTopology)
        {
            const int32 Topology[] = {Part.HostId,Part.LinkId,Part.Rotation,Part.ExtraSupports.Num(),Part.AssemblyPath.Num()};
            CRC = FCrc::MemCrc32(Topology,sizeof(Topology),CRC);
            if (!Part.ExtraSupports.IsEmpty())
                CRC = FCrc::MemCrc32(Part.ExtraSupports.GetData(),Part.ExtraSupports.Num()*sizeof(int32),CRC);
            if (!Part.AssemblyPath.IsEmpty())
                CRC = FCrc::MemCrc32(Part.AssemblyPath.GetData(),Part.AssemblyPath.Num()*sizeof(int32),CRC);
        }
        // 根变换的方向基不受四元数等价符号影响。毫米和十万分之一单位向量足以检出错层和错向。
        const auto Origin = Part.Floor.GetLocation() * 10.;
        const auto X = Part.Floor.GetUnitAxis(EAxis::X) * 100000.;
        const auto Z = Part.Floor.GetUnitAxis(EAxis::Z) * 100000.;
        const int64 Pose[] = {Part.Id, Part.FloorId, Part.HostId, int64(Part.Kind),
            Part.Rotation,
            FMath::RoundToInt64(Origin.X), FMath::RoundToInt64(Origin.Y), FMath::RoundToInt64(Origin.Z),
            FMath::RoundToInt64(X.X), FMath::RoundToInt64(X.Y), FMath::RoundToInt64(X.Z),
            FMath::RoundToInt64(Z.X), FMath::RoundToInt64(Z.Y), FMath::RoundToInt64(Z.Z)};
        PoseCRC = FCrc::MemCrc32(Pose, sizeof(Pose), PoseCRC);
        if (!Part.AssemblyPath.IsEmpty())
            PoseCRC = FCrc::MemCrc32(Part.AssemblyPath.GetData(), Part.AssemblyPath.Num()*sizeof(int32), PoseCRC);
        if (!Part.ExtraSupports.IsEmpty())
            PoseCRC = FCrc::MemCrc32(Part.ExtraSupports.GetData(),Part.ExtraSupports.Num()*sizeof(int32),PoseCRC);
        if (Part.LinkId || Part.Spec.Shape != EGHShape::None)
        {
            const int32 Shape[] = {Part.LinkId, int32(Part.Spec.Shape), Part.Spec.Material, Part.Spec.Finish,
                Part.LocalCm.X, Part.LocalCm.Y, Part.LocalCm.Z};
            PoseCRC = ShapeDigest(Part,PoseCRC);
            CRC = ShapeDigest(Part,CRC);
            PoseCRC = FCrc::MemCrc32(Shape, sizeof(Shape), PoseCRC);
            CRC = FCrc::MemCrc32(Shape, sizeof(Shape), CRC);
        }
        if (Part.ModuleDamage) CRC = FCrc::MemCrc32(&Part.ModuleDamage,sizeof(int32),CRC);
        if (Part.Drill.Edited())
        {
            CRC = GeometryDigest(Part,CRC);
            if (bCompareVoxel)
            {
                const auto Shape = VoxelDrill::Repack(Part);
                const int32 Key[] = {Part.Id,Shape ? Shape->NumBoxes() : INDEX_NONE};
                VoxelCRC = FCrc::MemCrc32(Key,sizeof(Key),VoxelCRC);
                if (Shape) VoxelCRC = DrillDigest(*Shape,VoxelCRC);
            }
        }
        for (const int32 Lower : Part.BrokenSupports) CRC = FCrc::MemCrc32(&Lower, sizeof(Lower), CRC);
        CRC = FaceDigest(Part.BrokenFaces,CRC);
    }
    const FString Extra = bCompareVoxel ? FString::Printf(TEXT(" voxel=%08x"),VoxelCRC) : FString();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building state rev=%d parts=%d crc=%08x pose=%08x%s"),
        Revision,Parts.Num(),CRC,PoseCRC,*Extra);
}
#endif
