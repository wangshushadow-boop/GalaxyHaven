#include "Planet/GHTerrainSync.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"

namespace
{
    constexpr int32 TerrainPageSize = 1024;
}

bool GH::Planet::FTerrainInbox::Append(const FGHTerrainPage& Page, int32 Current)
{
    if (Page.Offset < 0 || Page.Total < Page.Offset || Page.Building < 0 || Page.Revision < 0 || Page.Revision < Current ||
        (Page.Base != INDEX_NONE && (Page.Base != Current || Page.Revision <= Current)) ||
        Page.Samples.Num() != FMath::Min(TerrainPageSize, Page.Total - Page.Offset) ||
        (Page.Total && Page.Samples.IsEmpty()) || Page.RockCount < 0 ||
        Page.RemovedTrees.Num() > MaxHomeTrees ||
        (Page.Offset + Page.Samples.Num() != Page.Total &&
            (!Page.RemovedTrees.IsEmpty() || Page.RockCount || Page.RockHash))) return false;
    if (!Page.Offset)
    {
        if (Revision != INDEX_NONE && Page.Base != INDEX_NONE) return false;
        *this = {};
        Base = Page.Base;
        Revision = Page.Revision;
        Building = Page.Building;
        Total = Page.Total;
    }
    if (Page.Offset != Values.Num() || Page.Base != Base || Page.Revision != Revision ||
        Page.Building != Building || Page.Total != Total)
        return false;

    for (const auto& Sample : Page.Samples)
    {
        const auto Material = Sample.FillMaterial;
        if (!FMath::IsFinite(Sample.Density) || FVector(Sample.Point).GetAbsMax() > 1.e6 + 32. ||
            Values.Contains(Sample.Point)) return false;
        if (Material != Inventory::ResourceCount)
        {
            if (Sample.Density >= 0 || (Material != Inventory::Soil && Material != Inventory::Stone)) return false;
            Fills.Add(Sample.Point, static_cast<Inventory::EResource>(Material));
        }
        Values.Add(Sample.Point, Sample.Density);
    }
    if (Values.Num() == Total)
    {
        RemovedTrees = Page.RemovedTrees;
        RockCount = Page.RockCount;
        RockHash = Page.RockHash;
    }
    return true;
}

UGHTerrainSync::UGHTerrainSync()
{
    SetIsReplicatedByDefault(true);
}

void UGHTerrainSync::BeginSync(FSimpleDelegate Schedule)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || BoundScene.IsValid() || !State || !State->HasAuthority() || !State->Home().Scene()) return;
    BoundScene = State->Home().Scene();
    QueuedRevision = State->Home().Revision();
    OnPending = MoveTemp(Schedule);
    BoundScene->OnTerrainEdited.AddUObject(this, &ThisClass::Queue);
    OnPending.ExecuteIfBound();
}

void UGHTerrainSync::StopSync()
{
    bStopped = true;
    if (auto* Scene = BoundScene.Get()) Scene->OnTerrainEdited.RemoveAll(this);
    BoundScene.Reset();
    OnPending.Unbind();
    Pending.Empty();
    PendingTrees.Empty();
    Outgoing.Empty();
    OutgoingTrees.Empty();
    Inbox = {};
}

bool UGHTerrainSync::CanSend(const UGHHomeState& Home) const
{
    // 施工造成的建筑修订可能先发布。等最终格点和树号都入队，再冻结两份数据。
    return !bStopped && Sending == INDEX_NONE && BoundScene.IsValid() && BoundScene.Get() == Home.Scene() &&
        BoundScene->IsReady() && QueuedRevision == Home.Revision();
}

bool UGHTerrainSync::Confirmed(int32 Revision) const
{
    return !bStopped && BoundScene.IsValid() && Revision >= 0 && Revision == Applied &&
        Sending == INDEX_NONE && Inbox.Revision == INDEX_NONE;
}

bool UGHTerrainSync::CollisionReady(int32 Revision) const
{
    // 在途页面仍暂存时，已提交的上一批可以继续用于落地确认。
    if (bStopped || !BoundScene.IsValid() || Revision < 0 || Applied != Revision) return false;
    int32 Count = 0;
    uint32 Hash = 0;
    // 刚体可先于或晚于地表到达。按形状与释放版本核对，顺序和当前位置不参与。
    for (const auto* Rock : TActorRange<AGHFallenRock>(GetWorld()))
    {
        // Actor 通道可能已收到下一批落石。只核对已提交的这一批，专服另查新落石是否进入落点。
        if (Rock->ReleaseRevision() > Revision) continue;
        const auto* Body = Rock->GetRootComponent();
        if (!Rock->GetRock() || !Body || !Body->IsCollisionEnabled() || !Body->IsPhysicsStateCreated()) return false;
        ++Count;
        Hash += Rock->ShapeCRC();
    }
    return Count == RockCount && Hash == RockHash;
}

void UGHTerrainSync::Queue(const TSet<FIntVector>& Points, TConstArrayView<int32> RemovedTrees)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || !State || !BoundScene.IsValid() || State->Home().Scene() != BoundScene.Get()) return;
    Pending.Append(Points);
    PendingTrees.Append(RemovedTrees.GetData(), RemovedTrees.Num());
    QueuedRevision = State->Home().Revision();
    OnPending.ExecuteIfBound();
}

void UGHTerrainSync::RequestSnapshot()
{
    // 建筑解包失败时该批地形可能只暂存在客户端。两份数据从同一快照重新开始。
    Applied = INDEX_NONE;
}

void UGHTerrainSync::SendNext(int32 Building)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !CanSend(State->Home()) || Confirmed(QueuedRevision)) return;
    const auto* Scene = BoundScene.Get();
    const auto Field = State->Home().Terrain();
    Sending = QueuedRevision;
    RequiredBuilding = Building;
    Offset = 0;
    const auto Add = [&](FIntVector Key, float Value)
    {
        auto& Sample = Outgoing.AddDefaulted_GetRef();
        Sample.Point = Key;
        Sample.Density = Value;
        Sample.FillMaterial = Field->FillAt(Key);
    };
    if (Applied == INDEX_NONE)
    {
        Outgoing.Reserve(Field->GetChanges().Num());
        for (const auto& Pair : Field->GetChanges()) Add(Pair.Key, Pair.Value);
        for (const auto& Tree : Field->Trees())
            if (Field->TreeRemoved(Tree.Id)) OutgoingTrees.Add(Tree.Id);
        PendingTrees.Reset();
    }
    else
    {
        Outgoing.Reserve(Pending.Num());
        for (FIntVector Key : Pending) Add(Key, Field->GetChanges().FindChecked(Key));
        OutgoingTrees = MoveTemp(PendingTrees);
        OutgoingTrees.Sort();
    }
    Pending.Reset();
    RockCount = Scene->GetRocks().Num();
    RockHash = 0;
    for (const auto& Actor : Scene->GetRocks())
        if (auto* Rock = Actor.Get()) RockHash += Rock->ShapeCRC();
    SendPage();
}

void UGHTerrainSync::SendPage()
{
    FGHTerrainPage Page;
    Page.Base = Applied;
    Page.Revision = Sending;
    Page.Building = RequiredBuilding;
    Page.Offset = Offset;
    Page.Total = Outgoing.Num();
    const int32 Count = FMath::Min(TerrainPageSize, Page.Total - Offset);
    if (Count) Page.Samples.Append(Outgoing.GetData() + Offset, Count);
    Offset += Count;
    if (Offset == Page.Total)
    {
        Page.RemovedTrees = MoveTemp(OutgoingTrees);
        Page.RockCount = RockCount;
        Page.RockHash = RockHash;
    }
    ClientSamples(++PageSequence, Page);
}

void UGHTerrainSync::ClientSamples_Implementation(uint32 Sequence, const FGHTerrainPage& Page)
{
    if (bStopped || Sequence <= PageSequence) return;
    const bool bSnapshotStart = Page.Base == INDEX_NONE && !Page.Offset;
    const bool bInOrder = Sequence == PageSequence + 1 || bSnapshotStart;
    PageSequence = Sequence;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (State && bSnapshotStart && BoundScene.IsExplicitlyNull()) BoundScene = State->Home().Scene();
    bool bOK = State && BoundScene.IsValid() && State->Home().Scene() == BoundScene.Get() &&
        bInOrder && Inbox.Append(Page, State->Home().Revision());
    if (bOK && Inbox.Values.Num() < Inbox.Total)
    {
        ServerApplied(Sequence, INDEX_NONE, false);
        return;
    }
    // 末页回执只允许专服发送同批建筑。旧现场继续使用到两份数据齐备。
    if (bOK)
    {
        const int32 Current = State->Structures().Revision();
        bOK = Inbox.Building == Current ? InstallReceived(State->Home()) :
            Inbox.Building > Current && State->Home().CanApplyTerrain(Inbox.RemovedTrees, Inbox.Base, Inbox.Revision);
    }
    if (!bOK) Inbox = {};
    ServerApplied(Sequence, bOK ? Page.Revision : Applied, !bOK);
}

bool UGHTerrainSync::ReadyFor(const UGHHomeState& Home, int32 Terrain, int32 Building) const
{
    if (Terrain < 0 || Building < 0 || bStopped || !BoundScene.IsValid() || Home.Scene() != BoundScene.Get()) return false;
    if (Inbox.Revision == INDEX_NONE) return Home.Revision() == Terrain && Confirmed(Terrain);
    return Inbox.Revision == Terrain && Inbox.Building == Building && Inbox.Values.Num() == Inbox.Total;
}

bool UGHTerrainSync::InstallReceived(UGHHomeState& Home)
{
    if (Inbox.Revision == INDEX_NONE) return true;
    if (Home.Scene() != BoundScene.Get() ||
        !Home.ApplyTerrain(Inbox.Values, Inbox.Fills, Inbox.RemovedTrees, Inbox.Base, Inbox.Revision)) return false;
    Applied = Inbox.Revision;
    RockCount = Inbox.RockCount;
    RockHash = Inbox.RockHash;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain applied seq=%u samples=%d total=%d rev=%d rocks=%d trees_removed=%d"),
        PageSequence, Inbox.Total, Home.Terrain()->GetChanges().Num(), Applied, RockCount, Inbox.RemovedTrees.Num());
    Inbox = {};
    return true;
}

void UGHTerrainSync::ServerApplied_Implementation(uint32 Sequence, int32 AppliedRevision, bool bRejected)
{
    if (bStopped || !BoundScene.IsValid() || Sending == INDEX_NONE || Sequence != PageSequence) return;
    const bool bMore = Offset < Outgoing.Num();
    if (!bRejected && bMore && AppliedRevision == INDEX_NONE)
    {
        SendPage();
        return;
    }
    if (Applied == INDEX_NONE) Outgoing.Empty();
    else Outgoing.Reset();
    OutgoingTrees.Reset();
    if (!bRejected && !bMore && AppliedRevision == Sending)
    {
        Applied = Sending;
        bRetried = false;
    }
    else if (Applied == INDEX_NONE && bRetried)
    {
        StopSync();
        UE_LOG(LogTemp, Error, TEXT("GalaxyHaven terrain snapshot rejected rev=%d"), Sending);
        ClientSyncFailed();
        return;
    }
    else
    {
        bRetried = Applied == INDEX_NONE;
        Applied = INDEX_NONE;
        UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven terrain resync seq=%u rev=%d"), Sequence, Sending);
    }
    Sending = INDEX_NONE;
    OnPending.ExecuteIfBound();
}

void UGHTerrainSync::ClientSyncFailed_Implementation()
{
    if (bStopped) return;
    StopSync();
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
        State->Home().Fail(NSLOCTEXT("GHPlanet", "SyncFailed", "地形快照连续校验失败，请重新连接服务器。"));
}
