#include "Building/GHBuildingSync.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Building/GHBuildingWire.h"
#include "Engine/World.h"
#include "Interaction/GHSite.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Algo/BinarySearch.h"
#include "Misc/CommandLine.h"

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
    PrimaryComponentTick.TickInterval = .1f;
}

void UGHBuildingSync::BeginSync()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || !State || !State->HasAuthority() || BoundScene.IsValid()) return;
    BoundScene = State->Planet().Scene();
    SetComponentTickEnabled(true);
    SendNext();
}

void UGHBuildingSync::StopSync()
{
    bStopped = true;
    SetComponentTickEnabled(false);
    BoundScene.Reset();
    Active = {};
    Target = {};
    Known.Empty();
    Targets.Empty();
    Outgoing.Reset();
    Ground = {};
    TerrainInbox = {};
    Inbox = {};
}

bool UGHBuildingSync::Covers(const FBox& Bounds, double MarginCm) const
{
    const auto Box = GH::Planet::FChunkBox::FromWorld(GH::Planet::FrameFor(GetWorld()), Bounds, MarginCm);
    if (!Box) return false;
    bool bAll = true;
    Box->Visit([&](FIntVector Key) { bAll &= Covers(Key); });
    return bAll;
}

bool UGHBuildingSync::WantsDebris(int32 Id) const
{
    return Active.Groups.Contains(Id) || (Outgoing && Target.Groups.Contains(Id));
}

bool UGHBuildingSync::WantsRock(uint32 Hash) const
{
    return Algo::BinarySearch(Active.Rocks, Hash) != INDEX_NONE ||
        (Outgoing && Algo::BinarySearch(Target.Rocks, Hash) != INDEX_NONE);
}

bool UGHBuildingSync::CanEdit(int32 Terrain, int32 Building, uint32 CoverageGeneration) const
{
    return Ready() && CoverageGeneration == Active.Generation && Terrain >= 0 && Terrain <= AcceptedTerrain &&
        Building >= 0 && Building <= AcceptedBuilding;
}

bool GH::Interaction::CanEdit(const AController* Player, int32 Terrain, int32 Building,
    uint32 Generation, const FBox& Area, double Margin)
{
    const auto* Sync = Player ? Player->FindComponentByClass<UGHBuildingSync>() : nullptr;
    return Sync && Sync->CanEdit(Terrain, Building, Generation) && (!Area.IsValid || Sync->Covers(Area, Margin));
}

bool GH::Interaction::RequireTarget(AController* Player, const FBox& Area)
{
    auto* Sync = Player ? Player->FindComponentByClass<UGHBuildingSync>() : nullptr;
    return Sync && Sync->RequireTarget(Area);
}

bool UGHBuildingSync::AimAt(FVector Eye, FVector Direction, FVector Hit)
{
    const APawn* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn();
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || !Pawn || !State) return false;
    const bool bCovered = Covers(FBox(Hit, Hit), 1.);
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now >= NextAim && (!bCovered || FVector::DistSquared(Pawn->GetActorLocation(), Hit) >
        FMath::Square(State->Planet().Radii().ActiveM * 100.)))
    {
        NextAim = Now + (bCovered ? .5 : .15);
        ServerAim(Eye, Direction);
    }
    return bCovered && Ready();
}

void UGHBuildingSync::ServerAim_Implementation(FVector Eye, FVector_NetQuantizeNormal Direction)
{
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    const double Now = GetWorld()->GetTimeSeconds();
    if (!Pawn || !Pawn->Construction() || bStopped || !Installed || Now < NextAim) return;
    NextAim = Now + .1;
    FHitResult Hit;
    if (Pawn->Construction()->TracePlacement(Eye, Direction, Hit) == GH::Building::EPlacement::Ready)
        RequireTarget(FBox::BuildAABB(Hit.ImpactPoint, FVector(GH::Planet::FHomeTerrain::ChunkSize * 100.)));
}

bool UGHBuildingSync::RequireTarget(const FBox& Bounds)
{
    const auto Box = GH::Planet::FChunkBox::FromWorld(GH::Planet::FrameFor(GetWorld()), Bounds);
    if (bStopped || !Box) return false;
    // 拖建两端各自短时保留。只延长本次实际命中的块，移开准星后自动释放。
    bool bCovered = true;
    const double Until = GetWorld()->GetTimeSeconds() + 2.;
    Box->Visit([&](FIntVector Key)
    {
        bCovered &= Covers(Key);
        Targets.Add(Key, Until);
    });
    return bCovered && Ready();
}

void UGHBuildingSync::TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, Type, Tick);
    if (GetOwner()->HasAuthority()) SendNext();
    else CheckScene();
}

void UGHBuildingSync::SendNext()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = BoundScene.Get();
    if (bStopped || Outgoing || !Scene || !State || State->Planet().Scene() != Scene) return;

    // 只在游戏线程完整提交后取两份修订。分页期间不清理新施工的变化。
    const double Start = FPlatformTime::Seconds();
    const double Now = GetWorld()->GetTimeSeconds();
    for (auto It = Targets.CreateIterator(); It; ++It)
        if (It.Value() <= Now) It.RemoveCurrent();
    const auto& Player = *CastChecked<APlayerController>(GetOwner());
    if (!Scene->NetworkRange(Player, Active.Keys, Targets, Target.Keys, Target.Groups, Target.Rocks)) return;
    const bool bChanged = Target.Keys.Num() != Active.Keys.Num() || !Active.Keys.Includes(Target.Keys);
    if (!bChanged && Delivery.Revision == State->Planet().Structures().Revision() &&
        AcceptedTerrain == State->Planet().Revision() && Active.SameActors(Target)) return;

    Target.Generation = Active.Generation + uint32(bChanged);
    Outgoing = State->Planet().Structures().NextBatch(Delivery.Base, Delivery.Revision, Target.Keys, Target.Groups, Known);
    Ground.Base = Delivery.Base == INDEX_NONE ? INDEX_NONE : AcceptedTerrain;
    Ground.Building = Delivery.Revision;
    Ground.Collect(State->Planet(), Active, Target);
    PacketIndex = Offset = 0;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven region player=%s coverage=%u blocks=%d add=%d drop=%d terrain=%d samples=%d trees=%d build=%d records=%d linked=%d select_ms=%.3f"),
        *Player.GetName(), Target.Generation, Target.Keys.Num(), Ground.Added.Num(), Ground.Released.Num(),
        Ground.Revision, Ground.Samples.Num(), Ground.RemovedTrees.Num(), Ground.Building, Outgoing->Total,
        Outgoing->ExtraParts, (FPlatformTime::Seconds() - Start) * 1000.);
    SendPage();
}

void UGHBuildingSync::SendPage()
{
    const bool bFirst = !Offset && !PacketIndex;
    const auto Page = Ground.Slice(Offset);
    Offset += Page.Num();
    const auto& Packet = Outgoing->Packets[PacketIndex];
    // 末页地形可与首段建筑合发，长构件单独占页，避免合包超过引擎的可靠消息上限。
    const bool bBuild = Offset == Ground.Total && (!Page.Num() || Packet.Bytes.Num() <= 32 * 1024);
    ++Sequence;
    if (bBuild)
    {
        ++PacketIndex;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building page player=%s seq=%u base=%d rev=%d offset=%d count=%d total=%d bytes=%d"),
            *GetOwner()->GetName(), Sequence, Delivery.Base, Delivery.Revision, Packet.Offset, Packet.Count,
            Outgoing->Total, Packet.Bytes.Num());
        ClientPage(Sequence, bFirst, PacketIndex == Outgoing->Packets.Num(), Page, Delivery.Base, Packet.Bytes);
    }
    else ClientPage(Sequence, bFirst, false, Page, Delivery.Base, {});
}

void UGHBuildingSync::ClientPage_Implementation(uint32 InSequence, bool bFirst, bool bLast, const FGHTerrainPage& Page,
    int32 BuildingBase, const TArray<uint8>& Packet)
{
    using namespace GH::Building;
    if (bStopped || !InSequence || InSequence < Sequence) return;
    if (Sequence == InSequence) return ServerAck(Sequence, Acknowledged, bRejectedPage);

    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const bool bSnapshot = bFirst && Page.Base == INDEX_NONE && BuildingBase == INDEX_NONE;
    bool bOK = State && (InSequence == Sequence + 1 || bSnapshot) &&
        ((Page.Base == INDEX_NONE) == (BuildingBase == INDEX_NONE));
    Sequence = InSequence;
    if (bFirst)
    {
        bOK &= bSnapshot || (TerrainInbox.Revision == INDEX_NONE && !bRejectedPage);
        TerrainInbox = {};
        Inbox = {};
        if (State && bSnapshot && BoundScene.IsExplicitlyNull()) BoundScene = State->Planet().Scene();
    }
    else bOK &= TerrainInbox.Revision != INDEX_NONE;
    bOK = bOK && BoundScene.IsValid() && BoundScene.Get() == State->Planet().Scene() &&
        TerrainInbox.Append(Page, State->Planet().Revision()) &&
        (Packet.IsEmpty() ? Page.Num() > 0 : TerrainInbox.Received == TerrainInbox.Total);
    if (bOK && bLast)
        bOK = !Packet.IsEmpty() && TerrainInbox.Prepare(State->Planet(), Active);

    Acknowledged = INDEX_NONE;
    if (bOK && !Packet.IsEmpty())
    {
#if WITH_DEV_AUTOMATION_TESTS
        const int32 PreviousTerrain = State->Planet().Revision();
#endif
        const auto Receipt = State->Planet().Structures().ReceivePage(Inbox, BuildingBase, Page.Building, Packet, [&]
        {
            Active = MoveTemp(TerrainInbox.Target);
            Installed = Sequence;
            bReady = false;
            State->Planet().ApplyTerrain(*TerrainInbox.Prepared);
        }, bLast);
        bOK = bLast ? Receipt.Status == EReceive::Applied && Installed == Sequence :
            Receipt.Status == EReceive::Waiting;
        if (bOK && bLast && TerrainInbox.bActors) BoundScene->SyncContacts();
#if WITH_DEV_AUTOMATION_TESTS
        if (bOK && bLast && PreviousTerrain != State->Planet().Revision() &&
            FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven region applied seq=%u total=%d rev=%d rocks=%d"),
                Sequence, State->Planet().Terrain()->GetChanges().Num(), State->Planet().Revision(), Active.Rocks.Num());
#endif
        Acknowledged = Receipt.AppliedRevision;
    }
    if (bLast || !bOK)
    {
        TerrainInbox = {};
        Inbox = {};
    }
    bRejectedPage = !bOK;
    ServerAck(Sequence, Acknowledged, bRejectedPage);
    // 分页不等 Actor。即使刚体在飞行期间被拆除，后续移除批次也能正常到达。
    if (bOK && bLast) CheckScene();
}

void UGHBuildingSync::ServerAck_Implementation(uint32 InSequence, int32 AppliedRevision, bool bRejected)
{
    using namespace GH::Building;
    if (bStopped || !Outgoing || InSequence != Sequence) return;
    const auto Result = Delivery.Confirm(AppliedRevision, PacketIndex < Outgoing->Packets.Num(), bRejected);
    if (!Installed && (Result == EAck::More || Result == EAck::Complete)) OnInitialPage.ExecuteIfBound(InSequence);
    if (Result == EAck::More) return SendPage();
    if (Result == EAck::Complete)
    {
        Known = Outgoing->Ids;
        Active = MoveTemp(Target);
        AcceptedTerrain = Ground.Revision;
        AcceptedBuilding = Delivery.Revision;
        Installed = Sequence;
        bReady = false;
    }
    Outgoing.Reset();
    Ground = {};
    if (Result == EAck::Failed)
    {
        UE_LOG(LogTemp, Error, TEXT("GalaxyHaven building snapshot rejected rev=%d"), Delivery.Revision);
        CastChecked<AGHInventoryPlayerController>(GetOwner())->RejectLanding(
            NSLOCTEXT("GHBuilding", "SyncFailed", "区域快照连续校验失败，请重新连接服务器。"));
    }
    else if (Result == EAck::Snapshot) SendNext();
}

void UGHBuildingSync::CheckScene()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (bStopped || !State || !BoundScene.IsValid() || !State->Planet().Error().IsEmpty()) return;
    bReady = State->Planet().Structures().CheckSceneReady(Active.Groups) && Active.RocksReady(*GetWorld());
    SetComponentTickEnabled(!bReady);
    if (bReady) ServerReady(Installed);
}

void UGHBuildingSync::ServerReady_Implementation(uint32 Batch)
{
    if (!bStopped && Batch && Batch == Installed) bReady = true;
}
