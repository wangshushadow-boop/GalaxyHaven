#include "Building/GHBuildingState.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildingReplica.h"
#include "Building/GHBuildingWire.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"

void UGHBuildingState::RecordDelta(TConstArrayView<int32> Indices)
{
    auto& Before = BuildHistory[BuildRevision % HistorySize];
    Before.Reset();
    FBox Bounds(ForceInit);
    bool bMoving = false;
    const auto IndexBounds = [&](const FGHPlacedPart& Part, bool bAdd)
    {
        if (Part.GroupId)
        {
            bMoving = true;
            return;
        }
        const FBox Box = Part.StockBounds().TransformBy(Part.Pose());
        Bounds += Box;
        if (const auto Range = GH::Planet::FChunkBox::FromWorld(GH::Planet::FrameFor(GetWorld()), Box))
            Range->Visit([&](FIntVector Key)
            {
                auto& Chunk = BuildChunks.FindOrAdd(Key);
                Chunk.Revision = BuildRevision;
                if (bAdd) Chunk.Ids.Add(Part.Id);
                else Chunk.Ids.Remove(Part.Id);
            });
    };
    for (int32 Index : Indices)
    {
        // 移动前后都标脏。动态残件按当前扫掠范围订阅，不能用脱落前的位置。
        const auto& Part = HomePieces[Index];
        bool bWasMoving = false;
        if (Buildings.IsValidIndex(Index))
        {
            auto& Old = Buildings[Index];
            bWasMoving = Old.GroupId != 0;
            IndexBounds(Old,false);
            Before.Add(Part.Id,MoveTemp(Old));
        }
        else Buildings.AddDefaulted();
        Buildings[Index] = FGHPlacedPart{Part,BuildRevision};
        if (!bWasMoving || !Part.bRemoved) IndexBounds(Buildings[Index],true);
    }
    if (auto* State = Cast<AGHGalaxyGameState>(GetOwner()))
        State->Planet().StructureHistory.Record(BuildRevision, bMoving ? FBox(ForceInit) : Bounds);
#if WITH_DEV_AUTOMATION_TESTS
    GH::Building::TraceBuildingState(Buildings, BuildRevision);
#endif
}

int32 GH::Building::NextBase(int32 Confirmed, int32 Latest, int32 Capacity)
{
    return Confirmed < 0 || Latest - Confirmed > Capacity ? INDEX_NONE : Confirmed;
}

TSharedPtr<const GH::Building::FBuildingBatch> UGHBuildingState::NextBatch(int32& Base, int32& Revision,
    const TSet<FIntVector>& Keys, const TSet<int32>& Groups, const TSet<int32>& Known)
{
    using namespace GH::Building;
    TSet<int32> Ids;
    for (const auto Key : Keys)
        if (const auto* Chunk = BuildChunks.Find(Key)) Ids.Append(Chunk->Ids);
    for (int32 Group : Groups)
        for (int32 I : DebrisMembers(Group)) Ids.Add(Buildings[I].Id);
    const int32 Direct = Ids.Num();

    // 从可见件沿正反接头闭包，引用的基准、断口另一端和残件组成员都不可截断。
    const auto* Spatial = Grid();
    TArray<int32> Queue = Ids.Array();
    TSet<int32> Uppers, ExpandedGroups;
    const auto Include = [&](int32 Id)
    {
        if (Id <= 0) return;
        bool bSeen;
        Ids.Add(Id,&bSeen);
        if (!bSeen) Queue.Add(Id);
    };
    for (int32 N = 0; N < Queue.Num(); ++N)
    {
        const auto& Part = Buildings[Spatial->FindSlot(Queue[N])];
        Include(Part.FloorId);
        for (int32 K = 0; K < Part.SupportCount(); ++K) Include(Part.SupportAt(K));
        Uppers.Reset();
        Spatial->CollectUppers(Part.Id,Uppers);
        for (int32 I : Uppers) Include(Buildings[I].Id);
        if (Part.GroupId && !ExpandedGroups.Contains(Part.GroupId))
        {
            ExpandedGroups.Add(Part.GroupId);
            for (int32 I : DebrisMembers(Part.GroupId)) Include(Buildings[I].Id);
        }
    }
    Queue.Sort();
    // 历史越窗时，变更件独立编码。没有改变的本地件仍保留，远区施工不触发整区重发。
    Base = Revision;
    Revision = BuildRevision;
    const bool bPredict = NextBase(Base,Revision,HistorySize) != INDEX_NONE;
    TArray<FGHPlacedPart> Previous, Records;
    uint32 CoverageCRC = 0;
    for (int32 Id : Queue)
    {
        const auto& Part = Buildings[Spatial->FindSlot(Id)];
        CoverageCRC = ExtendCoverageCRC(CoverageCRC,Part);
        if (Base != INDEX_NONE && Known.Contains(Id))
        {
            if (Part.Revision <= Base) continue;
            if (bPredict)
                for (int32 V = Base; V < Part.Revision; ++V)
                    if (const auto* Old = BuildHistory[(V+1) % HistorySize].Find(Id))
                    {
                        Previous.Add(*Old);
                        break;
                    }
        }
        Records.Add(Part);
    }
    if (Base != INDEX_NONE)
        for (int32 Id : Known)
            if (!Ids.Contains(Id)) Records.AddDefaulted_GetRef().Id = Id;
    auto Batch = EncodeBuildings(Base,Revision,Records,Previous,CoverageCRC);
    Batch->Ids = MoveTemp(Ids);
    Batch->ExtraParts = Queue.Num()-Direct;
    return Batch;
}

GH::Building::FPageResult UGHBuildingState::ReceivePage(GH::Building::FInbox& Inbox, int32 Base, int32 Revision,
    const TArray<uint8>& Packet, TFunctionRef<void()> InstallTerrain, bool bLast)
{
    using namespace GH::Building;
    check(!GetOwner()->HasAuthority());
    TConstArrayView<FGHPlacedPart> Previous;
    if (NextBase(Base,Revision,HistorySize) != INDEX_NONE) Previous = Buildings;
    auto Status = Base != INDEX_NONE && Base != BuildRevision ? EPage::Invalid :
        DecodeBuildings(Inbox, Base, Revision, Packet, Previous);
    if ((Status == EPage::Complete) != bLast) Status = EPage::Invalid;
    // 在途页和被拒绝的候选都不改变已安装现场的可用性。
    if (Status == EPage::More) return {EReceive::Waiting, BuildRevision};
#if WITH_DEV_AUTOMATION_TESTS
    // 仅指定客户端故意破坏两次首批快照，走正常的解包、拒绝和重试路径。
    if (Status == EPage::Complete && Inbox.Base == INDEX_NONE && BuildRevision == INDEX_NONE &&
        RecoveryCount < 2 && FParse::Param(FCommandLine::Get(), TEXT("GHRejectBuildSnapshots")))
    {
        if (Inbox.Records.IsEmpty()) Inbox.Records.AddDefaulted();
        Inbox.Records.Last().Id = 0;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building test reject snapshot rev=%d attempt=%d"),
            Revision, RecoveryCount + 1);
    }
    Baseline::FSample Sample;
    const int32 SceneCount = HomePieces.Num();
    const double Start = FPlatformTime::Seconds();
#endif
    const auto Result = Status == EPage::Complete ?
        ReceiveBuildings(Inbox.Base,Inbox.Revision,Inbox.Records,Inbox.CoverageCRC,InstallTerrain) : EApply::NeedSnapshot;
#if WITH_DEV_AUTOMATION_TESTS
    const double Duration = FPlatformTime::Seconds()-Start;
    Sample.Finish(TEXT("replica"),-1,-1,Revision,int32(Result),SceneCount,Duration);
    if (FParse::Param(FCommandLine::Get(),TEXT("GHTraceBuildSync")))
        UE_LOG(LogTemp, Display, TEXT("StockPerf replica rev=%d records=%d result=%d elapsed_ms=%.4f"),
            Revision,Inbox.Records.Num(),int32(Result),1000.*Duration);
#endif
    int32 AppliedRevision = BuildRevision;
#if WITH_DEV_AUTOMATION_TESTS
    if (Result == EApply::Ignored && AppliedRevision < Revision && bDiscardAfterAck)
    {
        // 在临时副本上完成真实校验与提交，确认后丢弃该副本，模拟下一笔才发现的缺口。
        auto Temporary = Buildings;
        ApplyRecords(Temporary, AppliedRevision, Base, Revision, SkippedRecords,nullptr,Inbox.CoverageCRC);
        bDiscardAfterAck = false;
    }
#endif
    Inbox = {};
    const bool bRejected = Result == EApply::NeedSnapshot;
    if (bRejected || AppliedRevision < Revision)
    {
#if WITH_DEV_AUTOMATION_TESTS
        ++RecoveryCount;
#endif
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building resync current=%d base=%d rev=%d page=%d bytes=%d"),
            BuildRevision, Base, Revision, int32(Status), Packet.Num());
        return {bRejected ? EReceive::Rejected : EReceive::Waiting, AppliedRevision};
    }
    return {Result == EApply::Applied ? EReceive::Applied : EReceive::Ignored, AppliedRevision};
}

GH::Building::EApply UGHBuildingState::ReceiveBuildings(int32 Base, int32 Revision,
    TConstArrayView<FGHPlacedPart> Records, TOptional<uint32> CoverageCRC, TFunctionRef<void()> InstallTerrain)
{
    using namespace GH::Building;
    check(!GetOwner()->HasAuthority());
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
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage ValidationTime(&Baseline::FSample::Validate);
#endif
    const auto Result = ApplyRecords(Buildings,BuildRevision,Base,Revision,Records,&Changed,CoverageCRC);
#if WITH_DEV_AUTOMATION_TESTS
    ValidationTime.Stop();
#endif
    if (Result != EApply::Applied) return Result;
    bWaitingForBuildings = true;
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage InstallTime(&Baseline::FSample::Install);
#endif

    auto* Scene = ActiveScene();
    if (Base != INDEX_NONE && Records.IsEmpty())
    {
        InstallTerrain();
        return Result;
    }

    // 换区时下标可能全部移动，按稳定编号接回仍有效的碰撞体。
    TArray<FPiece> Old;
    if (Changed.IsEmpty()) Old = MoveTemp(HomePieces);
    HomePieces.SetNum(Buildings.Num());
    if (Changed.IsEmpty())
    {
        for (int32 I = 0; I < Buildings.Num(); ++I)
        {
            auto& Part = HomePieces[I];
            Part = FPiece{Buildings[I]};
            const int32 Slot = BuildingGrid ? BuildingGrid->FindSlot(Part.Id) : INDEX_NONE;
            if (Old.IsValidIndex(Slot) && Part.CanReuseBody(Old[Slot]))
            {
                Part.Body = Old[Slot].Body;
                Old[Slot].Body.Reset();
            }
        }
        if (Scene)
            for (const auto& Previous : Old)
                if (auto* Box = Previous.Body.Get()) Scene->RemoveBuilding(*Box);
        DebrisIndices.Reset();
    }
    else for (int32 I : Changed)
    {
        auto& Previous = HomePieces[I];
        FPiece Part{Buildings[I]};
        if (Part.CanReuseBody(Previous)) Part.Body = Previous.Body;
        else if (auto* Box = Previous.Body.Get(); Box && Scene) Scene->RemoveBuilding(*Box);
        Previous = MoveTemp(Part);
    }
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage GridTime(&Baseline::FSample::InstallGrid);
#endif
    UpdateBuildingGrid(Changed);
#if WITH_DEV_AUTOMATION_TESTS
    GridTime.Stop();
#endif
    // 到此两份记录均已通过校验；先安装已备好的地表，再向表现层发布建筑。
    InstallTerrain();
    // 本地碰撞失败不等同于缺页。数据版本已通过校验，重发同一版无法修复物理场景。
    if (Scene && Scene->IsReady() && !SyncBuildings(*Scene, Changed))
        Scene->FailBuildingCollision();
#if WITH_DEV_AUTOMATION_TESTS
    InstallTime.Stop();
    TraceBuildingState(Buildings, BuildRevision);
#endif
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building applied base=%d rev=%d records=%d parts=%d"),
        Base, Revision, Records.Num(), HomePieces.Num());
    return Result;
}

bool UGHBuildingState::CheckSceneReady(const TSet<int32>& Groups)
{
    // 数据收件已单独确认。旧组分裂后可能沿用原编号，要等独立的 Actor 通道追平实际成员。
    bWaitingForBuildings = true;
    const auto* Scene = ActiveScene();
    if (BuildRevision < 0 || !Scene || !Scene->IsReady()) return false;
    const auto HasCollision = [](const USceneComponent* Body)
    {
        return Body && Body->IsRegistered() && Body->IsPhysicsStateCreated() && Body->IsCollisionEnabled();
    };
    for (int32 Id : Groups)
    {
        const auto Indices = DebrisMembers(Id);
        const auto* Group = Scene->FindDebris(Id);
        if (Indices.IsEmpty() || !Group || !Group->IsActiveGroup() || !HasCollision(Group->GetRootComponent())) return false;
        const auto& Members = Group->GetMembers();
        if (Members.Num() != Indices.Num()) return false;
        for (int32 I = 0; I < Indices.Num(); ++I)
            if (Members[I].Id != HomePieces[Indices[I]].Id) return false;
    }
    // 远端只需要记录。未激活的固定件不能阻塞不同区域的玩家入场。
    for (const auto& Part : HomePieces)
    {
        if (!Part.Fixed()) continue;
        if (const auto* Body = Part.Body.Get())
        {
            if (Body->GetOwner() != Scene || !HasCollision(Body)) return false;
        }
        else if (Scene->WantsCollision(Part.WorldBounds())) return false;
    }
    bWaitingForBuildings = false;
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UGHBuildingState::ReplaySkippedBuildDeltaForTest()
{
    if (GetOwner()->HasAuthority() || SkippedRecords.IsEmpty()) return false;
    const int32 Revision = SkippedRecords[0].Revision;
    const auto Result = ReceiveBuildings(Revision - 1, Revision, SkippedRecords,{},[] {});
    SkippedRecords.Reset();
    return Result == GH::Building::EApply::Ignored;
}
#endif

// 以无前置版本的完整分包保存结构，和联机基线共用接头、断口、体素及支撑校验。
bool UGHBuildingState::SerializeStructures(FArchive& Ar)
{
    using namespace GH::Building;
    if (bCommitting || !IsReady() || HomePieces.Num() != Buildings.Num()) return false;
    if (Ar.IsSaving())
    {
        auto Batch = EncodeBuildings(INDEX_NONE, BuildRevision, Buildings, {});
        int32 Count = Batch->Packets.Num();
        Ar << BuildRevision << Count;
        for (auto& Packet : Batch->Packets) Ar << Packet.Bytes;
    }
    else
    {
        int32 Revision = 0, Count = 0;
        Ar << Revision << Count;
        if (Ar.IsError() || Count < 1 || !HomePieces.IsEmpty()) return false;
        FInbox Inbox;
        for (int32 I = 0; I < Count; ++I)
        {
            TArray<uint8> Packet;
            Ar << Packet;
            const auto Expected = I + 1 == Count ? EPage::Complete : EPage::More;
            if (Ar.IsError() || DecodeBuildings(Inbox, INDEX_NONE, Revision, Packet, {}) != Expected) return false;
        }
        TArray<FGHPlacedPart> Records;
        int32 Previous = INDEX_NONE;
        if (ApplyRecords(Records, Previous, INDEX_NONE, Revision, Inbox.Records) != EApply::Applied) return false;
        BuildRevision = Revision;
        TArray<int32> All;
        for (const auto& Record : Records) All.Add(HomePieces.Add(FPiece{Record}));
        // 重启后没有旧连接，所有区块都以本次修订作为增量同步起点。
        UpdateBuildingGrid({});
        if (!All.IsEmpty()) RecordDelta(All);
    }
    Ar << PendingFootings << PendingReleaseChunks;
    if (Ar.IsError()) return false;
    // 移动残件按组存一份刚体。普通存档只读现场，不能像卸载场景那样移交碰撞和计时器。
    for (auto& Part : HomePieces)
    {
        if (!Part.GroupId || Part.Id != Part.GroupId) continue;
        TSharedPtr<FMotion> Data;
        if (Ar.IsSaving()) Data = ReadMotion(ActiveScene(), Part);
        else
        {
            Data = MakeShared<FMotion>();
            Part.Motion = Data;
        }
        if (!Data) return false;
        Ar << Data->Pose << Data->Velocity << Data->Spin << Data->bSleeping << Data->bFromFire;
        if (Ar.IsError() || !Data->Pose.IsValid() || Data->Velocity.ContainsNaN() || Data->Spin.ContainsNaN()) return false;
    }
    return !Ar.IsError();
}
