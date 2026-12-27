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
    if (Page.Offset < 0 || Page.Total < Page.Offset || Page.Revision < Current ||
        (Page.Base != INDEX_NONE && (Page.Base != Current || Page.Revision <= Current)) ||
        Page.Samples.Num() != FMath::Min(TerrainPageSize, Page.Total - Page.Offset) ||
        (Page.Total && Page.Samples.IsEmpty()) || Page.RockCount < 0 ||
        Page.RemovedTrees.Num() > MaxHomeTrees ||
        (!Page.RemovedTrees.IsEmpty() && Page.Offset + Page.Samples.Num() != Page.Total)) return false;
    if (!Page.Offset)
    {
        if (Revision != INDEX_NONE && Page.Base != INDEX_NONE) return false;
        *this = {};
        Base = Page.Base;
        Revision = Page.Revision;
        Total = Page.Total;
    }
    if (Page.Offset != Values.Num() || Page.Base != Base || Page.Revision != Revision || Page.Total != Total)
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
    return true;
}

UGHTerrainSync::UGHTerrainSync()
{
    SetIsReplicatedByDefault(true);
}

void UGHTerrainSync::BeginSync(FSimpleDelegate WhenCurrent)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HasAuthority() || !State->Home().Scene() || !State->Home().Terrain()) return;
    OnCurrent = MoveTemp(WhenCurrent);
    State->Home().Scene()->OnTerrainEdited.AddUObject(this, &ThisClass::Queue);
    SendNext();
}

bool UGHTerrainSync::Confirmed(int32 Revision) const
{
    return Revision >= 0 && Revision == Applied && Sending == INDEX_NONE && Inbox.Revision == INDEX_NONE;
}

bool UGHTerrainSync::CollisionReady(int32 Revision) const
{
    if (!Confirmed(Revision)) return false;
    int32 Count = 0;
    uint32 Hash = 0;
    // 刚体可先于或晚于地表到达。按形状与释放版本核对，顺序和当前位置不参与。
    for (const auto* Rock : TActorRange<AGHFallenRock>(GetWorld()))
    {
        const auto* Body = Rock->GetRootComponent();
        if (!Rock->GetRock() || !Body || !Body->IsCollisionEnabled() || !Body->IsPhysicsStateCreated()) return false;
        ++Count;
        Hash += Rock->ShapeCRC();
    }
    return Count == RockCount && Hash == RockHash;
}

void UGHTerrainSync::Queue(const TSet<FIntVector>& Points, TConstArrayView<int32> RemovedTrees)
{
    Pending.Append(Points);
    PendingTrees.Append(RemovedTrees.GetData(), RemovedTrees.Num());
    SendNext();
}

void UGHTerrainSync::SendNext()
{
    if (Sending != INDEX_NONE) return;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Scene = State ? State->Home().Scene() : nullptr;
    if (!Scene || !Scene->IsReady()) return;
    if (Confirmed(State->Home().Revision()))
    {
        OnCurrent.ExecuteIfBound();
        return;
    }
    const auto Field = State->Home().Terrain();
    Sending = State->Home().Revision();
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
    if (Sequence <= PageSequence) return;
    const bool bSnapshotStart = Page.Base == INDEX_NONE && !Page.Offset;
    const bool bInOrder = Sequence == PageSequence + 1 || bSnapshotStart;
    PageSequence = Sequence;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    bool bOK = State && bInOrder && Inbox.Append(Page, State->Home().Revision());
    if (bOK && Inbox.Values.Num() < Inbox.Total)
    {
        ServerApplied(Sequence, INDEX_NONE, false);
        return;
    }
    if (bOK) bOK = State->Home().ApplyTerrain(Inbox.Values, Inbox.Fills, Page.RemovedTrees, Inbox.Base, Inbox.Revision);
    if (bOK)
    {
        Applied = Inbox.Revision;
        RockCount = Page.RockCount;
        RockHash = Page.RockHash;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain applied seq=%u samples=%d total=%d rev=%d rocks=%d trees_removed=%d"),
            Sequence, Inbox.Total, State->Home().Terrain()->GetChanges().Num(), Applied, RockCount, Page.RemovedTrees.Num());
    }
    Inbox = {};
    ServerApplied(Sequence, Applied, !bOK);
}

void UGHTerrainSync::ServerApplied_Implementation(uint32 Sequence, int32 AppliedRevision, bool bRejected)
{
    if (Sending == INDEX_NONE || Sequence != PageSequence) return;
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
        OnCurrent.Unbind();
        if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
            if (auto* Scene = State->Home().Scene()) Scene->OnTerrainEdited.RemoveAll(this);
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
    SendNext();
}

void UGHTerrainSync::ClientSyncFailed_Implementation()
{
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
        State->Home().Fail(NSLOCTEXT("GHPlanet", "SyncFailed", "地形快照连续校验失败，请重新连接服务器。"));
}
