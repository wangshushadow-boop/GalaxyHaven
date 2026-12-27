#include "Building/GHBuildingSync.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Building/GHBuildingWire.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHTerrainSync.h"
#include "Planet/GHHomeScene.h"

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

void UGHBuildingSync::BeginSync(UGHTerrainSync& Terrain, FSimpleDelegate WhenReady)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HasAuthority()) return;
    OnCaughtUp = MoveTemp(WhenReady);
    State->Structures().OnRevisionPublished.AddUObject(this, &ThisClass::SendNext);
    // 地基变化可能在发布地形点之前触发建筑提交。每次地形追平后再检查待发建筑。
    Terrain.BeginSync(FSimpleDelegate::CreateUObject(this, &ThisClass::SendNext));
}

void UGHBuildingSync::SendNext()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bFailed || Outgoing || !State || Delivery.Revision == State->Structures().Revision()) return;
    if (!GetOwner()->FindComponentByClass<UGHTerrainSync>()->Confirmed(State->Home().Revision())) return;
    Outgoing = State->Structures().NextBatch(Delivery.Base, Delivery.Revision);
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
    if (InSequence != Sequence + 1 && Base != INDEX_NONE)
    {
        Sequence = InSequence;
        Inbox = {};
        ServerAck(Sequence, State->Structures().Revision(), true);
        return;
    }
    Sequence = InSequence;
    const auto Receipt = State->Structures().ReceivePage(Inbox, Base, Revision, Packet);
    ServerAck(Sequence, Receipt.AppliedRevision, Receipt.Status == EReceive::Rejected);
    // 确认接收不等待残件 Actor。若传输期间残件被清理，后续移除版本仍能到达。
    if (Receipt.Status == EReceive::Applied || (Receipt.Status == EReceive::Ignored && Base == INDEX_NONE)) CheckScene();
    else if (Receipt.Status != EReceive::Ignored) SetComponentTickEnabled(false);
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
        bFailed = true;
        OnCaughtUp.Unbind();
        if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Structures().OnRevisionPublished.RemoveAll(this);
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
        State->Home().Fail(NSLOCTEXT("GHBuilding", "SyncFailed", "建筑快照连续校验失败，请重新连接服务器。"));
    UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven building sync failed rev=%d"), InRevision);
}

void UGHBuildingSync::CheckScene()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Home().Error().IsEmpty())
    {
        SetComponentTickEnabled(false);
        return;
    }
    if (!State->Structures().CheckSceneReady())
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
    const int32 Build = State->Structures().Revision();
    const int32 Terrain = State->Home().Revision();
    if (ConfirmedBuild == Build && ConfirmedTerrain == Terrain) return;
    if (!Controller->FindComponentByClass<UGHTerrainSync>()->CollisionReady(Terrain)) return;
    ConfirmedBuild = Build;
    ConfirmedTerrain = Terrain;
    ServerSceneReady(Build, Terrain);
}

void UGHBuildingSync::TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, Type, Tick);
    if (GetOwner()->HasAuthority()) TryLand();
    else CheckScene();
}

void UGHBuildingSync::ServerSceneReady_Implementation(int32 Build, int32 Terrain)
{
    if (!OnCaughtUp.IsBound() || Outgoing || Build != Delivery.Revision ||
        !GetOwner()->FindComponentByClass<UGHTerrainSync>()->Confirmed(Terrain)) return;
    ConfirmedBuild = Build;
    ConfirmedTerrain = Terrain;
    TryLand();
}

void UGHBuildingSync::TryLand()
{
    SetComponentTickEnabled(false);
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !OnCaughtUp.IsBound() || Outgoing || !State->Home().Scene() || !State->Home().Scene()->IsReady() ||
        ConfirmedBuild != State->Structures().Revision() || ConfirmedTerrain != State->Home().Revision() ||
        !GetOwner()->FindComponentByClass<UGHTerrainSync>()->Confirmed(ConfirmedTerrain)) return;
    // 地锚重试成功时接触数可能没有变化，不一定会产生另一笔建筑消息。
    if (!State->Structures().FootingsReady())
    {
        SetComponentTickEnabled(true);
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building ready player=%s rev=%d terrain=%d parts=%d"),
        *GetOwner()->GetName(), ConfirmedBuild, ConfirmedTerrain, State->Structures().Pieces().Num());
    OnCaughtUp.Execute();
    OnCaughtUp.Unbind();
}
