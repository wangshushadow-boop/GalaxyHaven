#include "Building/GHBuildingSync.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Building/GHBuildingWire.h"
#include "Engine/World.h"
#include "Planet/GHTerrainSync.h"

GH::Building::EAck GH::Building::FDelivery::Confirm(int32 AppliedRevision, bool bMore, bool bRejected)
{
    // 中间页只确认收件。末页必须已提交整个版本，即便后面再没有玩家施工。
    if (!bRejected && bMore) return EAck::More;
    if (!bRejected && AppliedRevision == Revision)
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

void UGHBuildingSync::BeginSync(UGHTerrainSync& Terrain)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || BoundStructures.IsValid() || !State || !State->HasAuthority()) return;
    BoundStructures = &State->Structures();
    TerrainSync = &Terrain;
    BoundStructures->OnRevisionPublished.AddUObject(this, &ThisClass::SendNext);
    Terrain.BeginSync(FSimpleDelegate::CreateUObject(this, &ThisClass::SendNext));
}

void UGHBuildingSync::StopSync()
{
    bStopped = true;
    SetComponentTickEnabled(false);
    if (auto* Structures = BoundStructures.Get()) Structures->OnRevisionPublished.RemoveAll(this);
    BoundStructures.Reset();
    TerrainSync.Reset();
    Outgoing.Reset();
    Inbox = {};
}

bool UGHBuildingSync::Confirmed(int32 Building, int32 Terrain) const
{
    return Building >= 0 && Terrain >= 0 && !bStopped && AcceptedBuilding == Building && AcceptedTerrain == Terrain;
}

void UGHBuildingSync::SendNext()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Terrain = TerrainSync.Get();
    if (bStopped || !State || !Terrain || BoundStructures.Get() != &State->Structures() ||
        !Terrain->CanSend(State->Home())) return;

    if (Outgoing)
    {
        if (PacketIndex) return; // 已发出首页，只能由对应回执推进。
        if (Terrain->Confirmed(RequiredTerrain)) return SendPage();
        // 地形被拒收，未发出的建筑批次也退回上一条已确认基线。
        Delivery.Revision = Delivery.Base;
        Outgoing.Reset();
    }

    // 记录完整回执对应的版本对。下一批已出发也不应让上一批的落点确认立即失效。
    if (Delivery.Revision >= 0 && Terrain->Confirmed(RequiredTerrain))
    {
        AcceptedBuilding = Delivery.Revision;
        AcceptedTerrain = RequiredTerrain;
    }
    RequiredTerrain = State->Home().Revision();
    const bool bNewTerrain = !Terrain->Confirmed(RequiredTerrain);
    if (Delivery.Revision != State->Structures().Revision())
    {
        Outgoing = State->Structures().NextBatch(Delivery.Base, Delivery.Revision, bNewTerrain);
        PacketIndex = 0;
    }
    // 先冻结建筑，再开始地形分页。后续施工不抢占这批建筑，也不改写已发送的页面。
    if (bNewTerrain) Terrain->SendNext(Delivery.Revision);
    else if (Outgoing) SendPage();
}

void UGHBuildingSync::SendPage()
{
    const auto& Packet = Outgoing->Packets[PacketIndex++];
    ++Sequence;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building page player=%s seq=%u base=%d rev=%d offset=%d count=%d total=%d bytes=%d"),
        *GetOwner()->GetName(), Sequence, Delivery.Base, Delivery.Revision, Packet.Offset, Packet.Count,
        Outgoing->Total, Packet.Bytes.Num());
    ClientPage(Sequence, RequiredTerrain, Delivery.Base, Delivery.Revision, Packet.Bytes);
}

void UGHBuildingSync::ClientPage_Implementation(uint32 InSequence, int32 TerrainRevision, int32 Base, int32 Revision,
    const TArray<uint8>& Packet)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || !State || InSequence <= Sequence) return;
    auto* Terrain = GetOwner()->FindComponentByClass<UGHTerrainSync>();
    if ((InSequence != Sequence + 1 && Base != INDEX_NONE) || !Terrain ||
        !Terrain->ReadyFor(State->Home(), TerrainRevision, Revision))
    {
        Sequence = InSequence;
        Inbox = {};
        ServerAck(Sequence, State->Structures().Revision(), true);
        return;
    }
    Sequence = InSequence;
    const auto Receipt = State->Structures().ReceivePage(Inbox, Base, Revision, Packet);
    // 同一帧内提交完整现场。建筑校验拒绝时旧地形从未撤下，下一批快照覆盖暂存。
    if ((Receipt.Status == EReceive::Applied || Receipt.Status == EReceive::Ignored) &&
        State->Structures().Revision() == Revision && !Terrain->InstallReceived(State->Home()))
    {
        ServerAck(Sequence, Receipt.AppliedRevision, true);
        return;
    }
    ServerAck(Sequence, Receipt.AppliedRevision, Receipt.Status == EReceive::Rejected);
    // 确认接收不等待残件 Actor。若传输期间残件被清理，后续移除版本仍能到达。
    if (Receipt.Status == EReceive::Applied || (Receipt.Status == EReceive::Ignored && Base == INDEX_NONE)) CheckScene();
    else if (Receipt.Status != EReceive::Ignored) SetComponentTickEnabled(false);
}

void UGHBuildingSync::ServerAck_Implementation(uint32 InSequence, int32 AppliedRevision, bool bRejected)
{
    using namespace GH::Building;
    if (bStopped || !Outgoing || !PacketIndex || InSequence != Sequence) return;
    const auto Result = Delivery.Confirm(AppliedRevision, PacketIndex < Outgoing->Packets.Num(), bRejected);
    if (Result == EAck::More)
    {
        SendPage();
        return;
    }
    Outgoing.Reset();
    if (Result == EAck::Snapshot)
    {
        if (auto* Terrain = TerrainSync.Get()) Terrain->RequestSnapshot();
    }
    if (Result == EAck::Failed)
    {
        if (auto* Terrain = TerrainSync.Get()) Terrain->StopSync();
        StopSync();
        UE_LOG(LogTemp, Error, TEXT("GalaxyHaven building snapshot rejected rev=%d"), Delivery.Revision);
        ClientSyncFailed(Delivery.Revision);
        return;
    }
    SendNext();
}

void UGHBuildingSync::ClientSyncFailed_Implementation(int32 InRevision)
{
    if (bStopped) return;
    StopSync();
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
        State->Home().Fail(NSLOCTEXT("GHBuilding", "SyncFailed", "建筑快照连续校验失败，请重新连接服务器。"));
    UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven building sync failed rev=%d"), InRevision);
}

void UGHBuildingSync::CheckScene()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    // 建筑数据传完后，残件可能还在独立的 Actor 通道上。
    SetComponentTickEnabled(State && State->Home().Error().IsEmpty() && !State->Structures().CheckSceneReady());
}

void UGHBuildingSync::TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, Type, Tick);
    CheckScene();
}
