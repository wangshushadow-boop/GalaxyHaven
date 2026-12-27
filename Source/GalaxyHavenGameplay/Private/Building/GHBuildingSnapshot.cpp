#include "Building/GHBuildingState.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingReplica.h"
#include "Building/GHBuildingWire.h"
#include "Planet/GHHomeScene.h"

void UGHBuildingState::RecordDelta(TConstArrayView<int32> Indices)
{
    TArray<FGHPlacedPart> Delta;
    Delta.Reserve(Indices.Num());
    // 同一笔拆除、断裂或地形更新只提交一个版本。删除记录保留原 ID。
    for (int32 Index : Indices)
        Delta.Add(FGHPlacedPart{HomePieces[Index],BuildRevision});
    // 先对照上一版本编码一次，再更新基线。所有连接共享不可变的增量。
    BuildHistory[BuildRevision % HistorySize] = GH::Building::EncodeBuildings(
        BuildRevision-1, BuildRevision, Delta, Buildings, &AssemblySamples);
    BuildSnapshot.Reset();
    for (int32 I = 0; I < Indices.Num(); ++I)
    {
        if (Indices[I] == Buildings.Num()) Buildings.Add(MoveTemp(Delta[I]));
        else Buildings[Indices[I]] = MoveTemp(Delta[I]);
    }
#if WITH_DEV_AUTOMATION_TESTS
    GH::Building::TraceBuildingState(Buildings, BuildRevision);
#endif
}

int32 GH::Building::NextBase(int32 Confirmed, int32 Latest, int32 Capacity)
{
    return Confirmed < 0 || Latest - Confirmed > Capacity ? INDEX_NONE : Confirmed;
}

TSharedPtr<const GH::Building::FBuildingBatch> UGHBuildingState::NextBatch(int32& Base, int32& Revision)
{
    Base = GH::Building::NextBase(Revision, BuildRevision, HistorySize);
    if (Base != INDEX_NONE)
    {
        if (auto Delta = BuildHistory[(Base + 1) % HistorySize])
        {
            Revision = Base + 1;
            return Delta;
        }
    }
    // 首次连接或超出历史窗口。只有正在发送的连接持有快照强引用。
    Base = INDEX_NONE;
    Revision = BuildRevision;
    if (auto Snapshot = BuildSnapshot.Pin()) return Snapshot;
    auto Snapshot = GH::Building::EncodeBuildings(INDEX_NONE, Revision, Buildings, {});
    BuildSnapshot = Snapshot;
    return Snapshot;
}

GH::Building::FPageResult UGHBuildingState::ReceivePage(GH::Building::FInbox& Inbox, int32 Base, int32 Revision,
    const TArray<uint8>& Packet)
{
    using namespace GH::Building;
    check(!GetOwner()->HasAuthority());
    TConstArrayView<FGHPlacedPart> Previous;
    if (Base != INDEX_NONE) Previous = Buildings;
    const auto Status = Base != INDEX_NONE && Base != BuildRevision ? EPage::Invalid :
        DecodeBuildings(Inbox, Base, Revision, Packet, Previous);
    if (Status == EPage::More)
    {
        bWaitingForBuildings = true;
        return {EReceive::Waiting, BuildRevision};
    }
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
        ReceiveBuildings(Inbox.Base, Inbox.Revision, Inbox.Records) : EApply::NeedSnapshot;
#if WITH_DEV_AUTOMATION_TESTS
    const double Duration = FPlatformTime::Seconds()-Start;
    Sample.Finish(TEXT("replica"),-1,-1,Revision,int32(Result),SceneCount,Duration);
    if (FParse::Param(FCommandLine::Get(),TEXT("GHTraceBuildSync")))
        UE_LOG(LogTemp, Display, TEXT("StockPerf replica rev=%d records=%d result=%d elapsed_ms=%.4f"),
            Revision,Inbox.Records.Num(),int32(Result),1000.*Duration);
#endif
    Inbox = {};
    int32 AppliedRevision = BuildRevision;
#if WITH_DEV_AUTOMATION_TESTS
    if (Result == EApply::Ignored && AppliedRevision < Revision && bDiscardAfterAck)
    {
        // 在临时副本上完成真实校验与提交，确认后丢弃该副本，模拟下一笔才发现的缺口。
        auto Temporary = Buildings;
        ApplyRecords(Temporary, AppliedRevision, Base, Revision, SkippedRecords);
        bDiscardAfterAck = false;
    }
#endif
    const bool bRejected = Result == EApply::NeedSnapshot;
    if (bRejected || AppliedRevision < Revision)
    {
        bWaitingForBuildings = true;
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
    TConstArrayView<FGHPlacedPart> Records)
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
    const auto Result = ApplyRecords(Buildings, BuildRevision, Base, Revision, Records, &Changed);
#if WITH_DEV_AUTOMATION_TESTS
    ValidationTime.Stop();
#endif
    if (Result != EApply::Applied) return Result;
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage InstallTime(&Baseline::FSample::Install);
#endif

    // 删除记录仍占用原槽位。正常增量只还原变更件，保留姿态和形状未变的碰撞体。
    auto* Scene = ActiveScene();
    HomePieces.SetNum(Buildings.Num());
    const auto Install = [&](int32 I)
    {
        FPiece Part{Buildings[I]};
        auto& Previous = HomePieces[I];
        if (Part.CanReuseBody(Previous))
            Part.Body = Previous.Body;
        else if (auto* Box = Previous.Body.Get(); Box && Scene) Scene->RemoveBuilding(*Box);
        Previous = MoveTemp(Part);
    };
    if (Changed.IsEmpty())
    {
        for (int32 I = 0; I < Buildings.Num(); ++I) Install(I);
    }
    else for (int32 I : Changed) Install(I);
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage GridTime(&Baseline::FSample::InstallGrid);
#endif
    UpdateBuildingGrid(Changed);
#if WITH_DEV_AUTOMATION_TESTS
    GridTime.Stop();
#endif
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

bool UGHBuildingState::CheckSceneReady()
{
    // 新的动态组可能还在另一个通道上。碰撞未就绪时不允许本地试放或拆除。
    const auto* Scene = ActiveScene();
    bWaitingForBuildings = !Scene || !Scene->IsReady() || HomePieces.ContainsByPredicate([Scene](const auto& Part)
    {
        return (Part.Fixed() && !Part.Body.IsValid()) || (Part.GroupId && !Scene->FindDebris(Part.GroupId));
    });
    return !bWaitingForBuildings;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UGHBuildingState::ReplaySkippedBuildDeltaForTest()
{
    if (GetOwner()->HasAuthority() || SkippedRecords.IsEmpty()) return false;
    const int32 Revision = SkippedRecords[0].Revision;
    const auto Result = ReceiveBuildings(Revision - 1, Revision, SkippedRecords);
    SkippedRecords.Reset();
    return Result == GH::Building::EApply::Ignored;
}
#endif
