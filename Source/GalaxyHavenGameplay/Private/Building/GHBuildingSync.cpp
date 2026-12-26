#include "Building/GHBuildingSync.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildingWire.h"
#include "Building/GHBlueprintTypes.h"
#include "Building/GHBuildingReplica.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/Crc.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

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
        double Geometry[] = {P.SubCm.X,P.SubCm.Y,P.SubCm.Z,P.Spec.StartCm,P.Spec.EndCm,
            P.Spec.StartSlope.X,P.Spec.StartSlope.Y,P.Spec.EndSlope.X,P.Spec.EndSlope.Y};
        return CoordinateDigest(Geometry,FCrc::MemCrc32(Rotation,sizeof(Rotation),CRC));
    }

    uint32 DrillDigest(const FGHDrillShape& Drill, uint32 CRC)
    {
        double Remaining[] = {Drill.Remaining};
        CRC = CoordinateDigest(Remaining,CRC);
        for (const auto& Box : Drill.Boxes)
        {
            double Bounds[] = {Box.Min.X,Box.Min.Y,Box.Min.Z,Box.Max.X,Box.Max.Y,Box.Max.Z};
            CRC = CoordinateDigest(Bounds,CRC);
        }
        return CRC;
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
}

#if WITH_DEV_AUTOMATION_TESTS
// 三端对照离散的构件归属和接头输入。运动浮点值随物理步变化，不参与摘要。
static void TraceBuildingState(const TArray<FGHPlacedPart>& Parts, int32 Revision)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync"))) return;
    uint32 CRC = 0, PoseCRC = 0;
    for (const auto& Part : Parts)
    {
        const int32 Fields[] = {Part.Id, Part.FloorId, Part.Revision, Part.Kind,
            Part.Contacts, Part.GroupId, Part.bRemoved, Part.BrokenSupports.Num()};
        CRC = FCrc::MemCrc32(Fields, sizeof(Fields), CRC);
        // 根变换的方向基不受四元数等价符号影响。毫米和十万分之一单位向量足以检出错层和错向。
        const auto Origin = Part.Floor.GetLocation() * 10.;
        const auto X = Part.Floor.GetUnitAxis(EAxis::X) * 100000.;
        const auto Z = Part.Floor.GetUnitAxis(EAxis::Z) * 100000.;
        const int64 Pose[] = {Part.Id, Part.FloorId, Part.HostId, Part.Kind,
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
        if (Part.Drill.Edited()) CRC = DrillDigest(Part.Drill,CRC);
        for (const int32 Lower : Part.BrokenSupports) CRC = FCrc::MemCrc32(&Lower, sizeof(Lower), CRC);
        CRC = FaceDigest(Part.BrokenFaces,CRC);
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building state rev=%d parts=%d crc=%08x pose=%08x"), Revision, Parts.Num(), CRC, PoseCRC);
}
#endif

void AGHGalaxyGameState::PublishPieces(TConstArrayView<int32> Indices)
{
    check(HasAuthority() && !Indices.IsEmpty());
    ++BuildRevision;
    // 在同一笔提交里追踪材料。不得等下一帧补墙后才检查已经消失的格子。
    if (auto* Scene = GetHomeScene())
        for (const auto& Pair : Scene->PreviousPawns)
            if (auto* Player = Pair.Key.Get()) Player->RefreshWinch(HomePieces, Indices);
    TArray<FGHPlacedPart> Delta;
    Delta.Reserve(Indices.Num());
    for (int32 Index : Indices)
    {
        const auto& Part = HomePieces[Index];
        // 同一笔拆除、断裂或地形更新只提交一个版本。记录保留原 ID，不复用旧槽中的构件。
        auto& Record = Delta.AddDefaulted_GetRef();
        Record.Id = Part.Id;
        Record.FloorId = Part.FloorId;
        Record.Kind = static_cast<uint8>(Part.Kind);
        Record.Rotation = Part.Rotation;
        Record.HostId = Part.HostId;
        Record.LinkId = Part.LinkId;
        Record.ExtraSupports = Part.ExtraSupports;
        Record.Spec = Part.Spec;
        Record.Twist = Part.Twist;
        Record.SubCm = Part.SubCm;
        Record.ModuleDamage = Part.ModuleDamage;
        Record.LocalCm = Part.LocalCm;
        Record.Floor = Part.Floor;
        Record.Contacts = Part.Contacts;
        Record.bRemoved = Part.bRemoved;
        Record.GroupId = Part.GroupId;
        Record.Drill = Part.Drill;
        Record.AssemblyPath = Part.AssemblyPath;
        Record.BrokenSupports = Part.BrokenSupports;
        Record.BrokenFaces = Part.BrokenFaces;
        Record.Revision = BuildRevision;
    }
    // 先对照上一版本编码一次，再更新基线。所有连接共享不可变的增量。
    BuildHistory[BuildRevision % HistorySize] = GH::Building::EncodeBuildings(
        BuildRevision-1, BuildRevision, Delta, Buildings, &AssemblySamples);
    BuildSnapshot.Reset();
    for (int32 I = 0; I < Indices.Num(); ++I)
    {
        if (Indices[I] == Buildings.Num()) Buildings.Add(MoveTemp(Delta[I]));
        else Buildings[Indices[I]] = MoveTemp(Delta[I]);
    }
    UpdateBuildingGrid(Indices);
#if WITH_DEV_AUTOMATION_TESTS
    TraceBuildingState(Buildings, BuildRevision);
#endif
    OnBuildingsChanged.Broadcast();
}

const GH::Building::FBuildingGrid* AGHGalaxyGameState::GetBuildingGrid() const
{
    return BuildingGrid && BuildingGrid->Num() == HomePieces.Num() ? BuildingGrid.Get() : nullptr;
}

void AGHGalaxyGameState::UpdateBuildingGrid(TConstArrayView<int32> Changed)
{
    if (!BuildingGrid) BuildingGrid = MakeShared<GH::Building::FBuildingGrid>();
    if (Changed.IsEmpty()) BuildingGrid->Reset(HomePieces);
    else BuildingGrid->Update(HomePieces, Changed);
}

GH::Building::EApply AGHGalaxyGameState::ReceiveBuildings(int32 Base, int32 Revision,
    TConstArrayView<FGHPlacedPart> Records)
{
    using namespace GH::Building;
    check(!HasAuthority());
#if WITH_DEV_AUTOMATION_TESTS
    // 仅测试用，保存一整笔未安装的增量，供恢复后重放。
    if (bSkipNextDelta && Base != INDEX_NONE && Revision > BuildRevision)
    {
        bSkipNextDelta = false;
        SkippedRecords.Reset();
        SkippedRecords.Append(Records.GetData(), Records.Num());
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building test skip revision=%d"), Revision);
        return EApply::Ignored;
    }
#endif
    TArray<int32> Changed;
    const auto Result = ApplyRecords(Buildings, BuildRevision, Base, Revision, Records, &Changed);
    if (Result != EApply::Applied) return Result;

    // 删除记录仍占用原槽位。正常增量只还原变更件，保留姿态和形状未变的碰撞体。
    auto* Scene = GetHomeScene();
    HomePieces.SetNum(Buildings.Num());
    const auto Install = [&](int32 I)
    {
        auto Part = RestorePiece(Buildings[I]);
        auto& Previous = HomePieces[I];
        if (Previous.Id == Part.Id && Previous.Fixed() && Part.Fixed() && Previous.Kind == Part.Kind &&
            Previous.Rotation == Part.Rotation && Previous.Spec == Part.Spec && Previous.LocalCm == Part.LocalCm &&
            Previous.Twist == Part.Twist && Previous.SubCm == Part.SubCm &&
            Previous.Floor.Equals(Part.Floor) && Previous.Drill == Part.Drill)
            Part.Body = Previous.Body;
        else if (auto* Box = Previous.Body.Get(); Box && Scene) Scene->RemoveBuilding(*Box);
        Previous = MoveTemp(Part);
    };
    if (Changed.IsEmpty())
    {
        for (int32 I = 0; I < Buildings.Num(); ++I) Install(I);
    }
    else for (int32 I : Changed) Install(I);
    UpdateBuildingGrid(Changed);
    if (Scene && Scene->IsReady()) Scene->SyncBuildings(Changed);
#if WITH_DEV_AUTOMATION_TESTS
    TraceBuildingState(Buildings, BuildRevision);
#endif
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building applied base=%d rev=%d records=%d parts=%d"),
        Base, Revision, Records.Num(), HomePieces.Num());
    return Result;
}

#if WITH_DEV_AUTOMATION_TESTS
bool AGHGalaxyGameState::ReplaySkippedBuildDeltaForTest()
{
    if (HasAuthority() || SkippedRecords.IsEmpty()) return false;
    const int32 Revision = SkippedRecords[0].Revision;
    const auto Result = ReceiveBuildings(Revision - 1, Revision, SkippedRecords);
    SkippedRecords.Reset();
    return Result == GH::Building::EApply::Ignored;
}
#endif

int32 GH::Building::NextBase(int32 Confirmed, int32 Latest, int32 Capacity)
{
    return Confirmed < 0 || Latest - Confirmed > Capacity ? INDEX_NONE : Confirmed;
}

namespace
{
    uint32 ContactHeader(const FGHPlacedPart& P, uint32 CRC)
    {
        const int32 Fields[] = {P.Id,P.FloorId,P.HostId,P.LinkId,P.Kind,P.Revision,P.GroupId,P.bRemoved,
            P.LocalCm.X,P.LocalCm.Y,P.LocalCm.Z,P.Rotation,int32(P.Spec.Shape),P.Spec.Material,
            P.Spec.Finish,P.Contacts,P.ModuleDamage};
        const auto Origin = P.Floor.GetLocation();
        const auto Rotation = P.Floor.GetRotation();
        const auto Scale = P.Floor.GetScale3D();
        double Frame[] = {Origin.X,Origin.Y,Origin.Z,Rotation.X,Rotation.Y,Rotation.Z,Rotation.W,Scale.X,Scale.Y,Scale.Z};
        CRC = CoordinateDigest(Frame,FCrc::MemCrc32(Fields,sizeof(Fields),CRC));
        return DrillDigest(P.Drill,ShapeDigest(P,CRC));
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

    int32 BuildingWords(const FGHPlacedPart& P)
    {
        return VariableWords(P) + 13 * P.Drill.Boxes.Num();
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
            if (const int32 Payload = VariableWords(Record))
            {
                const int32 Room = PageWords - (Words - Payload);
                check(Room > 0);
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
        if (EPart(Record.Kind) != EPart::Module ||
            Record.BrokenFaces.Num() > FGHBrokenFace::MaxFaces ||
            !Record.Drill.Valid()) return EPage::Invalid;
        Words += BuildingWords(Record);
    }
    if (Words > PageWords && (Page.Records.Num() != 1 || !Page.Records[0].Drill.Edited() ||
        VariableWords(Page.Records[0]))) return EPage::Invalid;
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

GH::Building::EAck GH::Building::FDelivery::Confirm(int32 AppliedRevision, bool bMore, bool bRejected)
{
    // 中间页只确认收件。末页必须已提交整个版本，即便后面再没有玩家施工。
    if (!bRejected && bMore) return EAck::More;
    if (!bRejected && AppliedRevision >= Revision)
    {
        bRetriedSnapshot = false;
        return EAck::Complete;
    }
    if (Base == INDEX_NONE && bRetriedSnapshot) return EAck::Failed;
    bRetriedSnapshot = Base == INDEX_NONE;
    Revision = INDEX_NONE;
    return EAck::Snapshot;
}

UGHBuildingSync::UGHBuildingSync()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UGHBuildingSync::BeginSync(FSimpleDelegate WhenReady)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HasAuthority()) return;
    OnCaughtUp = MoveTemp(WhenReady);
    State->OnBuildingsChanged.AddUObject(this, &ThisClass::SendNext);
    SendNext();
}

void UGHBuildingSync::SendNext()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (Outgoing || !State || Delivery.Revision == State->BuildRevision) return;
    Delivery.Base = GH::Building::NextBase(Delivery.Revision, State->BuildRevision, State->HistorySize);
    if (Delivery.Base != INDEX_NONE)
        Outgoing = State->BuildHistory[(Delivery.Revision+1) % State->HistorySize];
    if (Outgoing) ++Delivery.Revision;
    else
    {
        // 首次连接或超过增量窗口。只在发送期间共享同一版本的快照。
        Delivery.Base = INDEX_NONE;
        Delivery.Revision = State->BuildRevision;
        Outgoing = State->BuildSnapshot.Pin();
        if (!Outgoing)
        {
            Outgoing = GH::Building::EncodeBuildings(INDEX_NONE, Delivery.Revision, State->Buildings, {});
            State->BuildSnapshot = Outgoing;
        }
    }
    PacketIndex = 0;
    SendPage();
}

void UGHBuildingSync::SendPage()
{
    const auto& Packet = Outgoing->Packets[PacketIndex++];
    ++Sequence;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building page player=%s seq=%u base=%d rev=%d offset=%d count=%d total=%d bytes=%d"),
        *GetOwner()->GetName(), Sequence, Delivery.Base, Delivery.Revision, Packet.Offset, Packet.Count,
        Outgoing->Total, Packet.Bytes.Num());
    ClientPage(Sequence, Delivery.Base, Delivery.Revision, Packet.Bytes);
}

void UGHBuildingSync::ClientPage_Implementation(uint32 InSequence, int32 Base, int32 Revision,
    const TArray<uint8>& Packet)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || InSequence <= Sequence) return;
    Sequence = InSequence;
    TConstArrayView<FGHPlacedPart> Previous;
    if (Base != INDEX_NONE) Previous = State->Buildings;
    const auto Status = Base != INDEX_NONE && Base != State->BuildRevision ? EPage::Invalid :
        DecodeBuildings(Inbox, Base, Revision, Packet, Previous);
    if (Status == EPage::More)
    {
        State->bWaitingForBuildings = true;
        SetComponentTickEnabled(false);
        ServerAck(Sequence, State->BuildRevision, false);
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    // 仅指定客户端故意破坏两次首批快照，走正常的解包、拒绝和重试路径。
    if (Status == EPage::Complete && Inbox.Base == INDEX_NONE && State->BuildRevision == INDEX_NONE &&
        State->RecoveryCount < 2 && FParse::Param(FCommandLine::Get(), TEXT("GHRejectBuildSnapshots")))
    {
        if (Inbox.Records.IsEmpty()) Inbox.Records.AddDefaulted();
        Inbox.Records.Last().Id = 0;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building test reject snapshot rev=%d attempt=%d"),
            Revision, State->RecoveryCount + 1);
    }
#endif
#if WITH_DEV_AUTOMATION_TESTS
    const double Start = FPlatformTime::Seconds();
#endif
    const auto Result = Status == EPage::Complete ?
        State->ReceiveBuildings(Inbox.Base, Inbox.Revision, Inbox.Records) : EApply::NeedSnapshot;
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(),TEXT("GHTraceBuildSync")))
        UE_LOG(LogTemp, Display, TEXT("StockPerf replica rev=%d records=%d result=%d elapsed_ms=%.4f"),
            Revision,Inbox.Records.Num(),int32(Result),1000.*(FPlatformTime::Seconds()-Start));
#endif
    Inbox = {};
    int32 AppliedRevision = State->BuildRevision;
#if WITH_DEV_AUTOMATION_TESTS
    if (Result == EApply::Ignored && AppliedRevision < Revision && State->bDiscardAfterAck)
    {
        // 在临时副本上完成真实校验与提交，确认后丢弃该副本，模拟下一笔才发现的缺口。
        auto Temporary = State->Buildings;
        ApplyRecords(Temporary, AppliedRevision, Base, Revision, State->SkippedRecords);
        State->bDiscardAfterAck = false;
    }
#endif
    const bool bRejected = Result == EApply::NeedSnapshot;
    ServerAck(Sequence, AppliedRevision, bRejected);
    if (bRejected || AppliedRevision < Revision)
    {
        State->bWaitingForBuildings = true;
        SetComponentTickEnabled(false);
#if WITH_DEV_AUTOMATION_TESTS
        ++State->RecoveryCount;
#endif
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building resync current=%d base=%d rev=%d page=%d bytes=%d"),
            State->BuildRevision, Base, Revision, int32(Status), Packet.Num());
        return;
    }
    if (Result == EApply::Ignored) return;
    // 确认接收不等待残件 Actor。若传输期间残件被清理，后续移除版本仍能到达。
    CheckScene();
}

void UGHBuildingSync::ServerAck_Implementation(uint32 InSequence, int32 AppliedRevision, bool bRejected)
{
    using namespace GH::Building;
    if (!Outgoing || InSequence != Sequence) return;
    const auto Result = Delivery.Confirm(AppliedRevision, PacketIndex < Outgoing->Packets.Num(), bRejected);
    if (Result == EAck::More)
    {
        SendPage();
        return;
    }
    Outgoing.Reset();
    if (Result == EAck::Failed)
    {
        OnCaughtUp.Unbind();
        if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->OnBuildingsChanged.RemoveAll(this);
        UE_LOG(LogTemp, Error, TEXT("GalaxyHaven building snapshot rejected rev=%d"), Delivery.Revision);
        ClientSyncFailed(Delivery.Revision);
        return;
    }
    SendNext();
}

void UGHBuildingSync::ClientSyncFailed_Implementation(int32 InRevision)
{
    SetComponentTickEnabled(false);
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
    {
        State->bWaitingForBuildings = true;
        State->HomeError = NSLOCTEXT("GHBuilding", "SyncFailed", "建筑快照连续校验失败，请重新连接服务器。");
    }
    UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven building sync failed rev=%d"), InRevision);
}

void UGHBuildingSync::CheckScene()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || !Scene->IsReady()) return;
    // 新的动态组可能还在另一个通道上。碰撞未就绪时不允许本地试放或拆除。
    State->bWaitingForBuildings = State->GetHomePieces().ContainsByPredicate([Scene](const auto& Part)
    {
        return (Part.Fixed() && !Part.Body.IsValid()) || (Part.GroupId && !Scene->FindDebris(Part.GroupId));
    });
    if (State->bWaitingForBuildings)
    {
        SetComponentTickEnabled(true);
        return;
    }
    // 首次分配角色前等待所有碰撞通道。后续版本仍按页独立确认。
    const auto* Controller = CastChecked<APlayerController>(GetOwner());
    if (Controller->GetPawn())
    {
        SetComponentTickEnabled(false);
        return;
    }
    SetComponentTickEnabled(true);
    const int32 Build = State->GetBuildRevision();
    const int32 Terrain = State->GetTerrainRevision();
    if (Terrain < 0 || (ConfirmedBuild == Build && ConfirmedTerrain == Terrain)) return;
    ConfirmedBuild = Build;
    ConfirmedTerrain = Terrain;
    ServerSceneReady(Build, Terrain);
}

void UGHBuildingSync::TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, Type, Tick);
    CheckScene();
}

void UGHBuildingSync::ServerSceneReady_Implementation(int32 Build, int32 Terrain)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !OnCaughtUp.IsBound() || Outgoing || Build != Delivery.Revision ||
        Build != State->GetBuildRevision() || Terrain != State->GetTerrainRevision()) return;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building ready player=%s rev=%d terrain=%d parts=%d"),
        *GetOwner()->GetName(), Build, Terrain, State->GetHomePieces().Num());
    OnCaughtUp.Execute();
    OnCaughtUp.Unbind();
}
