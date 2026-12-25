#include "Building/GHBuildingSync.h"
#include "Building/GHBlockReplica.h"
#include "Building/GHBlueprintTypes.h"
#include "Building/GHBuildingReplica.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/Crc.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
// 三端对照离散的构件归属和接头输入。运动浮点值随物理步变化，不参与摘要。
static void TraceBuildingState(const TArray<FGHPlacedPart>& Parts, int32 Revision)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync"))) return;
    uint32 CRC = 0, PoseCRC = 0;
    for (const auto& Part : Parts)
    {
        const int32 Fields[] = {Part.Id, Part.FloorId, Part.Revision, Part.Kind, Part.Slot,
            Part.Contacts, Part.GroupId, Part.bRemoved, Part.BrokenSupports.Num(), Part.WallId, Part.Cells.Num()};
        CRC = FCrc::MemCrc32(Fields, sizeof(Fields), CRC);
        if (Part.bStone || Part.bDoorFrame || Part.bLeftStairs)
        {
            const uint8 Variant = Part.bStone ? 1 : Part.bLeftStairs ? 3 : 2;
            CRC = FCrc::MemCrc32(&Variant, sizeof(Variant), CRC);
            if (Part.bStone)
            {
                CRC = FCrc::MemCrc32(&Part.Surface, sizeof(Part.Surface), CRC);
                CRC = FCrc::MemCrc32(&Part.WallDefinitionId, sizeof(Part.WallDefinitionId), CRC);
            }
        }
        // 根变换的方向基不受四元数等价符号影响。毫米和十万分之一单位向量足以检出错层和错向。
        const auto Origin = Part.Floor.GetLocation() * 10.;
        const auto X = Part.Floor.GetUnitAxis(EAxis::X) * 100000.;
        const auto Z = Part.Floor.GetUnitAxis(EAxis::Z) * 100000.;
        const int64 Pose[] = {Part.Id, Part.FloorId, Part.HostId, Part.Level, Part.Kind, Part.Slot,
            Part.Rotation, Part.Offset.X, Part.Offset.Y, Part.GridCell.X, Part.GridCell.Y,
            Part.JointDamageA, Part.JointDamageB,
            FMath::RoundToInt64(Origin.X), FMath::RoundToInt64(Origin.Y), FMath::RoundToInt64(Origin.Z),
            FMath::RoundToInt64(X.X), FMath::RoundToInt64(X.Y), FMath::RoundToInt64(X.Z),
            FMath::RoundToInt64(Z.X), FMath::RoundToInt64(Z.Y), FMath::RoundToInt64(Z.Z),
            FMath::RoundToInt64(Part.FoundationDepth * 10.)};
        PoseCRC = FCrc::MemCrc32(Pose, sizeof(Pose), PoseCRC);
        if (!Part.AssemblyPath.IsEmpty())
            PoseCRC = FCrc::MemCrc32(Part.AssemblyPath.GetData(), Part.AssemblyPath.Num()*sizeof(int32), PoseCRC);
        if (!Part.ExtraSupports.IsEmpty())
            PoseCRC = FCrc::MemCrc32(Part.ExtraSupports.GetData(),Part.ExtraSupports.Num()*sizeof(int32),PoseCRC);
        if (Part.LinkId || Part.Spec.Shape != EGHShape::None)
        {
            const int32 Shape[] = {Part.LinkId, int32(Part.Spec.Shape), Part.Spec.Material, Part.Spec.Finish,
                Part.LocalCm.X, Part.LocalCm.Y, Part.LocalCm.Z};
            PoseCRC = FCrc::MemCrc32(Shape, sizeof(Shape), PoseCRC);
            CRC = FCrc::MemCrc32(Shape, sizeof(Shape), CRC);
        }
        // 完好构件保留原有摘要，受损后两侧按固定顺序参与三端校验。
        if (Part.JointDamageA || Part.JointDamageB)
        {
            const uint8 Damage[] = {Part.JointDamageA, Part.JointDamageB};
            CRC = FCrc::MemCrc32(Damage, sizeof(Damage), CRC);
        }
        if (!Part.Cells.IsEmpty()) CRC = FCrc::MemCrc32(Part.Cells.GetData(), Part.Cells.Num(), CRC);
        if (Part.Drill.Edited())
        {
            CRC = FCrc::MemCrc32(&Part.Drill.Remaining,sizeof(float),CRC);
            for (const auto& Box : Part.Drill.Boxes)
            {
                CRC = FCrc::MemCrc32(&Box.Min,sizeof(FVector),CRC);
                CRC = FCrc::MemCrc32(&Box.Max,sizeof(FVector),CRC);
            }
        }
        if (Part.WallCoverCuts) CRC = FCrc::MemCrc32(&Part.WallCoverCuts,sizeof(uint64),CRC);
        for (const auto& Hit : Part.WallDamage)
        {
            const uint16 Pair[] = {Hit.Cell, Hit.Damage};
            CRC = FCrc::MemCrc32(Pair, sizeof(Pair), CRC);
        }
        for (const int32 Lower : Part.BrokenSupports) CRC = FCrc::MemCrc32(&Lower, sizeof(Lower), CRC);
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
    auto& Delta = BuildHistory[BuildRevision % HistorySize];
    Delta.Reset(Indices.Num());
    for (int32 Index : Indices)
    {
        const auto& Part = HomePieces[Index];
        // 同一笔拆除、断裂或地形更新只提交一个版本。记录保留原 ID，不复用旧槽中的构件。
        if (Index == Buildings.Num()) Buildings.AddDefaulted();
        auto& Record = Buildings[Index];
        const auto Previous = MoveTemp(Record);
        Record.Id = Part.Id;
        Record.FloorId = Part.FloorId;
        Record.Kind = static_cast<uint8>(Part.Kind);
        Record.Slot = Part.Slot;
        Record.Rotation = Part.Rotation;
        Record.Level = Part.Level;
        Record.HostId = Part.HostId;
        Record.LinkId = Part.LinkId;
        Record.ExtraSupports = Part.ExtraSupports;
        Record.Spec = Part.Spec;
        Record.LocalCm = Part.LocalCm;
        Record.Offset = Part.Offset;
        Record.Floor = Part.Floor;
        Record.GridCell = Part.GridCell;
        Record.FoundationDepth = Part.FoundationDepth;
        Record.Contacts = Part.Contacts;
        Record.bRemoved = Part.bRemoved;
        Record.GroupId = Part.GroupId;
        Record.WallId = Part.WallId;
        Record.bLeftStairs = Part.bLeftStairs;
        Record.bStone = Part.bStone;
        Record.Surface = Part.Surface;
        Record.WallDefinitionId = Part.WallDefinitionId;
        Record.bDoorFrame = Part.bDoorFrame;
        Record.Cells = Part.Cells;
        Record.WallDamage = Part.WallDamage;
        Record.WallCoverCuts = Part.WallCoverCuts;
        Record.Drill = Part.Drill;
        Record.AssemblyPath = Part.AssemblyPath;
        Record.BrokenSupports = Part.BrokenSupports;
        Record.JointDamageA = Part.JointDamageA;
        Record.JointDamageB = Part.JointDamageB;
        Record.Revision = BuildRevision;
        auto& Wire = Delta.Add_GetRef(Record);
        GH::Building::PackWall(Wire, Previous.Id ? &Previous : nullptr);
#if WITH_DEV_AUTOMATION_TESTS
        if (Wire.WallId && FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven wall delta rev=%d wall=%d part=%d group=%d blocks=%d crc=%08x"),
                BuildRevision, Wire.WallId, Wire.Id, Wire.GroupId, Wire.Blocks.Num(), Wire.ShapeCRC);
#endif
    }
#if WITH_DEV_AUTOMATION_TESTS
    TraceBuildingState(Buildings, BuildRevision);
#endif
    OnBuildingsChanged.Broadcast();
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
    const auto Result = ApplyRecords(Buildings, BuildRevision, Base, Revision, Records);
    if (Result != EApply::Applied) return Result;

    // 两个数组都按 ID 排序。只复用同一构件、同一姿态的静态盒，消失或改形的旧盒先撤下。
    auto* Scene = GetHomeScene();
    TArray<FPiece> Next;
    Next.Reserve(Buildings.Num());
    int32 Old = 0;
    const auto RemoveOld = [&]
    {
        if (auto* Box = HomePieces[Old].Body.Get(); Box && Scene) Scene->RemoveBuilding(*Box);
        ++Old;
    };
    for (const auto& Record : Buildings)
    {
        auto& Part = Next.AddDefaulted_GetRef();
        Part.Id = Record.Id;
        Part.FloorId = Record.FloorId;
        Part.Kind = static_cast<EPart>(Record.Kind);
        Part.Slot = Record.Slot;
        Part.Rotation = Record.Rotation;
        Part.Level = Record.Level;
        Part.HostId = Record.HostId;
        Part.LinkId = Record.LinkId;
        Part.ExtraSupports = Record.ExtraSupports;
        Part.Spec = Record.Spec;
        Part.LocalCm = Record.LocalCm;
        Part.Offset = Record.Offset;
        Part.Floor = Record.Floor;
        Part.GridCell = Record.GridCell;
        Part.GridOrigin = Part.Floor;
        if (Part.Kind == EPart::Foundation)
            Part.GridOrigin.SetLocation(Part.Floor.TransformPosition(
                FVector(-double(Part.GridCell.X), -double(Part.GridCell.Y), 0.) * Wall::OriginalWidth));
        Part.FoundationDepth = Record.FoundationDepth;
        Part.Contacts = Record.Contacts;
        Part.bRemoved = Record.bRemoved;
        Part.GroupId = Record.GroupId;
        Part.WallId = Record.WallId;
        Part.bLeftStairs = Record.bLeftStairs;
        Part.bStone = Record.bStone;
        Part.Surface = Record.Surface;
        Part.WallDefinitionId = Record.WallDefinitionId;
        Part.bDoorFrame = Record.bDoorFrame;
        Part.Cells = Record.Cells;
        Part.WallDamage = Record.WallDamage;
        Part.WallCoverCuts = Record.WallCoverCuts;
        Part.WallCover = Part.WallCoverCuts;
        Part.Drill = Record.Drill;
        Part.AssemblyPath = Record.AssemblyPath;
        Part.BrokenSupports = Record.BrokenSupports;
        Part.JointDamageA = Record.JointDamageA;
        Part.JointDamageB = Record.JointDamageB;
        while (Old < HomePieces.Num() && HomePieces[Old].Id < Part.Id) RemoveOld();
        if (Old == HomePieces.Num() || HomePieces[Old].Id != Part.Id) continue;
        const auto& Previous = HomePieces[Old];
        if (Previous.Fixed() && Part.Fixed() && Previous.Kind == Part.Kind && Previous.Slot == Part.Slot &&
            Previous.Level == Part.Level && Previous.Rotation == Part.Rotation &&
            Previous.Spec == Part.Spec && Previous.LinkId == Part.LinkId && Previous.ExtraSupports == Part.ExtraSupports && Previous.LocalCm == Part.LocalCm &&
            Previous.HostId == Part.HostId && Previous.Offset == Part.Offset &&
            Previous.Floor.Equals(Part.Floor) && Previous.FoundationDepth == Part.FoundationDepth &&
            Previous.WallCoverCuts == Part.WallCoverCuts &&
            Previous.WallDamage == Part.WallDamage && Previous.Drill == Part.Drill &&
            (Previous.Cells == Part.Cells || (Part.Kind == EPart::Block && Scene && Scene->IsReady())))
        {
            if (Previous.Cells == Part.Cells)
            {
                Part.Body = Previous.Body;
                Part.WallCover = Previous.WallCover;
            }
            else Scene->RefreshBlock(Previous,Part);
            ++Old;
        }
        else RemoveOld();
    }
    while (Old < HomePieces.Num()) RemoveOld();
    HomePieces = MoveTemp(Next);
    if (Scene && Scene->IsReady()) Scene->SyncBuildings();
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
    int32 VariableWords(const FGHPlacedPart& P)
    {
        return P.BlockWords.Num()+P.AssemblyPath.Num()+P.ExtraSupports.Num()+P.BrokenSupports.Num();
    }

    int32 BuildingWords(const FGHPlacedPart& P)
    {
        return VariableWords(P) + P.WallDamage.Num() + (P.WallCoverCuts ? 2 : 0) + 13 * P.Drill.Boxes.Num();
    }

    // 只复制本页区间。先临时移走动态数组，避免深路径每发一页都复制全部剩余内容。
    void FragmentRecord(FGHPlacedPart& Record, FGHPlacedPart& Fragment, int32 Offset, int32 Count)
    {
        auto Blocks = MoveTemp(Record.BlockWords);
        auto Path = MoveTemp(Record.AssemblyPath);
        auto Links = MoveTemp(Record.ExtraSupports);
        auto Broken = MoveTemp(Record.BrokenSupports);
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
        Take(Blocks,Fragment.BlockWords,Record.BlockWords);
        Take(Path,Fragment.AssemblyPath,Record.AssemblyPath);
        Take(Links,Fragment.ExtraSupports,Record.ExtraSupports);
        Take(Broken,Fragment.BrokenSupports,Record.BrokenSupports);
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
                const int32 N = FMath::Min(Room, Payload - WordOffset);
                FragmentRecord(Record,Page.Records.AddDefaulted_GetRef(),WordOffset,N);
                WordOffset += N;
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
}

GH::Building::EPage GH::Building::FInbox::Append(const FGHBuildingPage& Page)
{
    const int32 Received = BlockWords.Num()+Path.Num()+Supports.Num()+Broken.Num();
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
        if (Record.BlockWords.Num() > Block::MaxWords || Record.WallDamage.Num() > Wall::Count ||
            !Record.Drill.Valid()) return EPage::Invalid;
        Words += BuildingWords(Record);
    }
    if (Words > PageWords && (Page.Records.Num() != 1 || !Page.Records[0].Drill.Edited() ||
        !Page.Records[0].BlockWords.IsEmpty())) return EPage::Invalid;
    if (Page.WordTotal || Received)
    {
        if (Page.Records.Num() != 1 || Page.WordTotal <= Page.WordOffset ||
            Page.WordTotal > Block::MaxWords+MaxPathEntries+2*MaxSupportEntries) return EPage::Invalid;
        const auto& Record = Page.Records[0];
        if (!VariableWords(Record) || VariableWords(Record) > Page.WordTotal - Received ||
            (!Record.BlockWords.IsEmpty() && EPart(Record.Kind) != EPart::Block) ||
            (Received && (Record.Id != BlockId || Page.WordTotal != WordTotal || Record.ShapeCRC != BlockCRC)) ||
            (!Path.IsEmpty() && !Record.BlockWords.IsEmpty()) ||
            (!Supports.IsEmpty() && (!Record.BlockWords.IsEmpty() || !Record.AssemblyPath.IsEmpty())) ||
            (!Broken.IsEmpty() && VariableWords(Record) != Record.BrokenSupports.Num()) ||
            Record.BlockWords.Num()+BlockWords.Num() > Block::MaxWords ||
            Record.AssemblyPath.Num()+Path.Num() > MaxPathEntries ||
            Record.ExtraSupports.Num()+Supports.Num() > MaxSupportEntries ||
            Record.BrokenSupports.Num()+Broken.Num() > MaxSupportEntries) return EPage::Invalid;
        BlockId = Record.Id;
        BlockCRC = Record.ShapeCRC;
        WordTotal = Page.WordTotal;
        BlockWords.Append(Record.BlockWords);
        Path.Append(Record.AssemblyPath);
        Supports.Append(Record.ExtraSupports);
        Broken.Append(Record.BrokenSupports);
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
        Record.BlockWords = MoveTemp(BlockWords);
        Record.AssemblyPath = MoveTemp(Path);
        Record.ExtraSupports = MoveTemp(Supports);
        Record.BrokenSupports = MoveTemp(Broken);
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
    if (bSending || !State || Delivery.Revision == State->BuildRevision) return;
    // 慢客户端超出共享历史窗口时直接从最新快照重建，不积压每个玩家的未发送队列。
    Delivery.Base = GH::Building::NextBase(Delivery.Revision, State->BuildRevision, State->HistorySize);
    if (Delivery.Base == INDEX_NONE)
    {
        Delivery.Revision = State->BuildRevision;
        Outgoing = State->Buildings;
        for (auto& Part : Outgoing) GH::Building::PackWall(Part);
    }
    else
    {
        ++Delivery.Revision;
        Outgoing = State->BuildHistory[Delivery.Revision % State->HistorySize];
    }
    Offset = WordOffset = 0;
    bSending = true;
    SendPage();
}

void UGHBuildingSync::SendPage()
{
    int32 Limit = GH::Building::PageSize;
#if WITH_DEV_AUTOMATION_TESTS
    // 联调时可缩小分页，少量构件也能覆盖跨页接收。
    FParse::Value(FCommandLine::Get(), TEXT("GHBuildPageSize="), Limit);
    Limit = FMath::Clamp(Limit, 1, GH::Building::PageSize);
#endif
    FGHBuildingPage Page;
    Page.Sequence = ++Sequence;
    Page.Base = Delivery.Base;
    Page.Revision = Delivery.Revision;
    GH::Building::FillBuildingPage(Page, Outgoing, Limit, Offset, WordOffset);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building page player=%s seq=%u base=%d rev=%d offset=%d count=%d total=%d"),
        *GetOwner()->GetName(), Sequence, Page.Base, Page.Revision, Page.Offset, Page.Records.Num(), Page.Total);
    ClientPage(Page);
}

void UGHBuildingSync::ClientPage_Implementation(const FGHBuildingPage& Page)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || Page.Sequence <= Sequence) return;
    Sequence = Page.Sequence;
    const auto Status = Inbox.Append(Page);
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
            Page.Revision, State->RecoveryCount + 1);
    }
#endif
    const auto Result = Status == EPage::Complete ?
        State->ReceiveBuildings(Inbox.Base, Inbox.Revision, Inbox.Records) : EApply::NeedSnapshot;
    Inbox = {};
    int32 AppliedRevision = State->BuildRevision;
#if WITH_DEV_AUTOMATION_TESTS
    if (Result == EApply::Ignored && AppliedRevision < Page.Revision && State->bDiscardAfterAck)
    {
        // 在临时副本上完成真实校验与提交，确认后丢弃该副本，模拟下一笔才发现的缺口。
        auto Temporary = State->Buildings;
        ApplyRecords(Temporary, AppliedRevision, Page.Base, Page.Revision, State->SkippedRecords);
        State->bDiscardAfterAck = false;
    }
#endif
    const bool bRejected = Result == EApply::NeedSnapshot;
    ServerAck(Sequence, AppliedRevision, bRejected);
    if (bRejected || AppliedRevision < Page.Revision)
    {
        State->bWaitingForBuildings = true;
        SetComponentTickEnabled(false);
#if WITH_DEV_AUTOMATION_TESTS
        ++State->RecoveryCount;
#endif
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building resync current=%d base=%d rev=%d"),
            State->BuildRevision, Page.Base, Page.Revision);
        return;
    }
    if (Result == EApply::Ignored) return;
    // 确认接收不等待残件 Actor。若传输期间残件被清理，后续移除版本仍能到达。
    CheckScene();
}

void UGHBuildingSync::ServerAck_Implementation(uint32 InSequence, int32 AppliedRevision, bool bRejected)
{
    using namespace GH::Building;
    if (!bSending || InSequence != Sequence) return;
    const auto Result = Delivery.Confirm(AppliedRevision, Offset < Outgoing.Num(), bRejected);
    if (Result == EAck::More)
    {
        SendPage();
        return;
    }
    Outgoing.Empty();
    bSending = false;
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
    if (!State || !OnCaughtUp.IsBound() || bSending || Build != Delivery.Revision ||
        Build != State->GetBuildRevision() || Terrain != State->GetTerrainRevision()) return;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building ready player=%s rev=%d terrain=%d parts=%d"),
        *GetOwner()->GetName(), Build, Terrain, State->GetHomePieces().Num());
    OnCaughtUp.Execute();
    OnCaughtUp.Unbind();
}
