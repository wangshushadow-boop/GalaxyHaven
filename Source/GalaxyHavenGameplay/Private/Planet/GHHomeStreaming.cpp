#include "Planet/GHHomeScene.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHChunkQueue.h"
#include "Planet/GHPlanetCharacter.h"
#include "Building/GHBuildingSync.h"
#include "Algo/BinarySearch.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace GH::Planet
{
    struct FLandingRegion
    {
        int32 Id = 0;
        FVector FocusCm = FVector::ZeroVector;
        TArray<FChunkKey> Keys;

        bool Init(const FPlanetFrame& Frame, int32 Number, FVector Focus)
        {
            if (Focus.ContainsNaN()) return false;
            FChunkDemand Local;
            if (!Local.RequireSphere(Frame.ToLocal(Focus), LandingRadiusM)) return false;
            Id = Number;
            FocusCm = Focus;
            Keys = Local.RequiredKeys();
            Keys.Sort(ChunkKeyLess);
            return !Keys.IsEmpty();
        }
    };

    // 一个角色保留一份上次有效的需求。某一帧的无效输入不能阻塞其他玩家的加载和回收。
    struct FPlayerDemand
    {
        FVector Center = FVector::ZeroVector;
        FVector Velocity = FVector::ZeroVector;
        FChunkDemand Local;

        bool Refresh(const AGHPlanetCharacter& Pawn, const FGHStreamingRadii& Radii)
        {
            const FVector Next = Pawn.GetActorLocation();
            const FVector Speed = Pawn.GetVelocity().GetClampedToMaxSize(12000.);
            if (Next.ContainsNaN() || Speed.ContainsNaN()) return false;
            const FVector P = FrameFor(Pawn.GetWorld()).ToLocal(Next);
            const FVector V = Speed / 100.;
            FChunkDemand Area;
            if (!Area.AddObserver(P, Radii) ||
                !Area.AddBox(FBox(ForceInit) + P + (P + V * .3), 3.) ||
                !Area.AddBox(FBox(ForceInit) + P + (P + V * .8), 6., true)) return false;
            Center = Next;
            Velocity = Speed;
            Local = MoveTemp(Area);
            return true;
        }
    };

    struct FChunkStreaming
    {
        FLandingRegion Plateau;
        TArray<FChunkKey> Restore;
        TMap<TWeakObjectPtr<const APlayerController>, FLandingRegion> Landings;
        TMap<TWeakObjectPtr<const AGHPlanetCharacter>, FPlayerDemand> Players;
        FGHStreamingRadii Radii;
        TMap<FChunkKey, double> PinnedUntil;
        FChunkQueue Queue;
        double NextDemand = 0.;
        double StartTime = FPlatformTime::Seconds();
        double InstallMs = 0.;
        bool bReopen = false;
        bool bContactsReady = false;
    };
}

using namespace GH::Planet;

void AGHHomeScene::Start(AGHGalaxyGameState& OwnerState, bool bReopen)
{
    State = &OwnerState;
    Streaming = MakeShared<FChunkStreaming>();
    auto& S = *Streaming;
    S.bReopen = bReopen;
    S.Radii = OwnerState.Planet().Radii();
    const auto Field = OwnerState.Planet().Terrain();
    const FVector Center = OwnerState.Planet().Frame().ToWorld(Field->Landmarks().Plateau).GridSnap(1.);
    if (!S.Plateau.Init(OwnerState.Planet().Frame(), 0, Center)) return FailStreaming();

    // 重开时，先恢复刚体下方和待复核地基的碰撞，再激活原来的现场。
    FChunkDemand Restore;
    if (!RestoreContacts(Restore)) return FailStreaming();
    S.Restore = Restore.RequiredKeys();
}

bool AGHHomeScene::SetLandingRegion(APlayerController& Player, int32 RegionId, FVector FocusCm)
{
    if (!Streaming || Player.GetWorld() != GetWorld() || RegionId <= 0) return false;
    FLandingRegion Region;
    if (!State.IsValid() || !Region.Init(State->Planet().Frame(), RegionId, FocusCm)) return false;
    Streaming->Landings.Add(&Player, MoveTemp(Region));
    Streaming->NextDemand = 0.;
    return true;
}

void AGHHomeScene::ReleaseLandingRegion(APlayerController& Player)
{
    if (!Streaming) return;
    Streaming->Landings.Remove(&Player);
    Streaming->NextDemand = 0.;
}

bool AGHHomeScene::LandingCovered(const APlayerController& Player, const TSet<FIntVector>& Keys) const
{
    const auto* Region = Streaming ? Streaming->Landings.Find(&Player) : nullptr;
    if (!Region || !State.IsValid() || !Streaming->bContactsReady) return false;
    for (const auto Key : Region->Keys)
        if (!Keys.Contains(Key)) return false;
    if (!State->HasAuthority()) return true;

    // 睡眠或移动不会推进世界修订。放行前仍要复核刚体是否在回执途中越过落地区边界。
    const auto* Sync = Player.FindComponentByClass<UGHBuildingSync>();
    TSet<FChunkKey> Area(Region->Keys);
    TSet<int32> Groups;
    TArray<uint32> CurrentRocks;
    CollectContacts(Area, Groups, CurrentRocks);
    return Sync && Keys.Includes(Area) && CurrentRocks == Sync->ConfirmedRocks() &&
        Groups.Num() == Sync->ConfirmedGroups().Num() && Groups.Includes(Sync->ConfirmedGroups());
}

bool AGHHomeScene::NetworkRange(const APlayerController& Player, const TSet<FIntVector>& Previous,
    const TMap<FIntVector, double>& Targets, TSet<FIntVector>& OutKeys, TSet<int32>& OutGroups, TArray<uint32>& OutRocks) const
{
    if (!bReady || !Streaming || !Streaming->bContactsReady || !State.IsValid() ||
        !State->HasAuthority() || Player.GetWorld() != GetWorld()) return false;
    OutKeys.Reset();
    OutGroups.Reset();
    OutRocks.Reset();
    if (const auto* Landing = Streaming->Landings.Find(&Player)) OutKeys.Append(Landing->Keys);
    if (const auto* Pawn = Player.GetPawn<AGHPlanetCharacter>(); Pawn && Pawn->GetController() == &Player)
    {
        // 接管角色的第一帧，流式队列可能还没有收集该角色。保持旧批直到同一份需求可用。
        if (const auto* Demand = Streaming->Players.Find(Pawn)) Demand->Local.Subscribe(Previous, OutKeys);
        if (Pawn->TransferUntil > GetWorld()->GetTimeSeconds())
            if (const auto Range = FChunkBox::FromWorld(State->Planet().Frame(), Pawn->TransferArea))
                Range->Visit([&](FChunkKey Key) { OutKeys.Add(Key); });
    }
    if (OutKeys.IsEmpty()) return false;
    for (const auto& Entry : Targets) OutKeys.Add(Entry.Key);
    CollectContacts(OutKeys, OutGroups, OutRocks);
    return true;
}

TOptional<FVector> AGHHomeScene::LandingCenter(const APlayerController& Player) const
{
    if (!Streaming) return {};
    const auto* Region = Streaming->Landings.Find(&Player);
    if (!Region) Region = &Streaming->Plateau;
    for (const auto Key : Region->Keys)
        if (!ChunkInstalled(Key)) return {};
    return Region->FocusCm;
}

bool AGHHomeScene::LandingDigest(const APlayerController& Player, int32 RegionId, bool bNatural, uint32& OutCRC) const
{
    if (!bReady || !Streaming || !State.IsValid()) return false;
    const auto* Region = Streaming->Landings.Find(&Player);
    if (!Region || Region->Id != RegionId || !Streaming->Queue.Digest(Region->Keys, bNatural, OutCRC)) return false;
    if (!bNatural)
    {
        for (const auto Key : Region->Keys)
            if (!ChunkInstalled(Key)) return false;
        const TSet<FChunkKey> Keys(Region->Keys);
        OutCRC = State->Planet().Terrain()->RegionEditsCRC(Keys, OutCRC);
        const auto* Sync = Player.FindComponentByClass<UGHBuildingSync>();
        if (!Sync || !LandingCollision(Keys, Sync->ConfirmedGroups(), OutCRC)) return false;
    }
    return true;
}

TSet<FIntVector> AGHHomeScene::InstalledTerrainKeys() const
{
    return Streaming ? Streaming->Queue.InstalledKeys() : TSet<FIntVector>{};
}

bool AGHHomeScene::TerrainInstalled(FIntVector Key) const
{
    const auto* Slot = Streaming ? Streaming->Queue.Find(Key) : nullptr;
    if (!Slot || !Slot->bInstalled) return false;
    if (!Slot->bHasSurface) return true;
    const auto* Surface = Chunks.FindRef(Key).Get();
    return Surface && Surface->IsRegistered() && Surface->IsPhysicsStateCreated() && Surface->IsCollisionEnabled();
}

bool AGHHomeScene::ChunkInstalled(FIntVector Key) const
{
    return ActiveChunks.Contains(Key) && TerrainInstalled(Key);
}

bool AGHHomeScene::WantsCollision(const FBox& WorldBounds) const
{
    if (!State.IsValid()) return false;
    const auto Range = FChunkBox::FromWorld(State->Planet().Frame(), WorldBounds);
    if (!Range) return false;
    bool bNeeded = false;
    Range->Visit([&](FChunkKey Key) { bNeeded |= ActiveChunks.Contains(Key); });
    return bNeeded;
}

bool AGHHomeScene::EnsureMovement(FVector FromCm, FVector ToCm, double MarginCm)
{
    if (FromCm.ContainsNaN() || ToCm.ContainsNaN()) return false;
    return EnsureArea(FBox(ForceInit) + FromCm + ToCm, MarginCm);
}

bool AGHHomeScene::EnsureSight(FVector Start, FVector End, double MarginCm)
{
    // 沿射线逐段保留碰撞。即使前段未就绪也一次登记全程。
    constexpr double Step = FHomeTerrain::ChunkSize * 100.;
    const double Length = FVector::Distance(Start, End);
    if (!FMath::IsFinite(Length) || Length > Step * 1024.) return false;
    const int32 Count = FMath::Max(1, FMath::CeilToInt32(Length / Step));
    FVector Previous = Start;
    bool bComplete = true;
    for (int32 I = 1; I <= Count; ++I)
    {
        const FVector Next = FMath::Lerp(Start, End, double(I) / Count);
        bComplete &= EnsureMovement(Previous, Next, MarginCm);
        Previous = Next;
    }
    return bComplete;
}

bool AGHHomeScene::EnsureArea(const FBox& WorldBounds, double MarginCm)
{
    if (!bReady || !Streaming) return false;
    if (!State.IsValid()) return false;
    const auto Range = FChunkBox::FromWorld(State->Planet().Frame(), WorldBounds, MarginCm);
    if (!Range) return false;
    const double Until = GetWorld()->GetTimeSeconds() + 2.;
    bool bSafe = true;
    Range->Visit([&](FChunkKey Key) { bSafe &= PinChunk(Key, Until); });
    return bSafe;
}

bool AGHHomeScene::PinChunk(FIntVector Key, double Until)
{
    const bool bInstalled = ChunkInstalled(Key);
    if (!bInstalled && !Streaming->PinnedUntil.Contains(Key)) Streaming->NextDemand = 0.;
    Streaming->PinnedUntil.Add(Key, Until);
    return bInstalled;
}

bool AGHHomeScene::RequireEdit(TConstArrayView<FIntVector> Keys)
{
    if (!Streaming || !bReady) return false;
    bool bComplete = true;
    const double Until = GetWorld()->GetTimeSeconds() + 2.;
    for (const auto& Key : Keys) bComplete &= PinChunk(Key, Until);
    return bComplete;
}

void AGHHomeScene::InvalidateChunks(TConstArrayView<FIntVector> Dirty)
{
    if (!Streaming || Dirty.IsEmpty()) return;
    Streaming->Queue.Invalidate(Dirty);
    OnTerrainInvalidated.Broadcast(Dirty);
}

void AGHHomeScene::RecordInstalled(const FChunkMesh& Chunk)
{
    Streaming->Queue.RecordInstalled(Chunk);
}

bool AGHHomeScene::HasObserver(FVector PointCm, bool bRetain) const
{
    if (!bReady || !Streaming || PointCm.ContainsNaN()) return false;
    const auto& Radii = Streaming->Radii;
    const double Limit = FMath::Square((bRetain ? Radii.PreloadM : Radii.ActiveM) * 100.);
    for (const auto& Pair : Streaming->Players)
        if (Pair.Key.IsValid() && FVector::DistSquared(Pair.Value.Center, PointCm) <= Limit) return true;
    return false;
}

bool AGHHomeScene::UpdateDemand()
{
    auto& S = *Streaming;
    const double Now = GetWorld()->GetTimeSeconds();
    FChunkDemand Demand;
    // 这些操作依赖原构件的碰撞身份，不能随观察者离开而失效。
    const auto& Structures = State->Planet().Structures();
    const auto& Parts = Structures.Pieces();
    const auto KeepPart = [&](int32 Id)
    {
        if (Id <= 0) return true;
        const int32 I = Algo::BinarySearchBy(Parts, Id, &GH::Building::FPiece::Id);
        return I == INDEX_NONE || !Parts[I].Fixed() || Demand.RequireWorld(State->Planet().Frame(), Parts[I].WorldBounds(), 1.);
    };
    for (const auto& Fire : Structures.Burns)
        if (!KeepPart(Fire.PieceId)) return false;
    for (const auto& Hit : Impacts.Pending())
        if (!KeepPart(Hit.Key)) return false;
    for (const int32 Id : Structures.PendingFootings)
        if (!KeepPart(Id)) return false;
    for (const auto Key : Structures.PendingReleaseChunks) Demand.Require(Key);
    TSet<TWeakObjectPtr<const AGHPlanetCharacter>> Seen;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        const auto* Controller = It->Get();
        if (!Controller || (!State->HasAuthority() && !Controller->IsLocalController())) continue;
        auto* Pawn = Controller->GetPawn<AGHPlanetCharacter>();
        if (!Pawn || Pawn->GetController() != Controller) continue;
        Seen.Add(Pawn);
        if (Pawn->TransferUntil > Now)
        {
            if (!Demand.RequireWorld(State->Planet().Frame(), Pawn->TransferArea, 0.)) return false;
            if (!State->HasAuthority() && !Pawn->bTransferReady)
            {
                const auto* Sync = Controller->FindComponentByClass<UGHBuildingSync>();
                if (Sync && Sync->Ready() && Sync->Covers(Pawn->TransferArea) && EnsureArea(Pawn->TransferArea, 0.))
                {
                    Pawn->bTransferReady = true;
                    Pawn->ServerTransferReady(Pawn->TransferId);
                }
            }
        }
        if (const auto* Tool = Pawn->WinchTool())
        {
            const auto& Winch = Tool->State();
            if (!KeepPart(Winch.A.Id) || !KeepPart(Winch.B.Id)) return false;
        }
        auto* Previous = S.Players.Find(Pawn);
        if (!Previous)
        {
            FPlayerDemand First;
            if (First.Refresh(*Pawn, S.Radii)) S.Players.Add(Pawn, MoveTemp(First));
        }
        else if (Previous->Center != Pawn->GetActorLocation() || Previous->Velocity != Pawn->GetVelocity())
            Previous->Refresh(*Pawn, S.Radii);
    }
    for (auto It = S.Players.CreateIterator(); It; ++It)
    {
        if (!Seen.Contains(It.Key())) It.RemoveCurrent();
        else Demand.Append(It.Value().Local);
    }
    if (bLoading || (S.Players.IsEmpty() && S.Landings.IsEmpty()))
        for (const auto Key : S.Plateau.Keys) Demand.Require(Key);
    for (const auto Key : S.Restore) Demand.Require(Key);
    for (auto It = S.Landings.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid()) It.RemoveCurrent();
        else for (const auto Key : It.Value().Keys) Demand.Require(Key);
    }
    for (auto It = S.PinnedUntil.CreateIterator(); It; ++It)
    {
        if (It.Value() <= Now) It.RemoveCurrent();
        else Demand.Require(It.Key());
    }

    // 接触区索引不完整时沿用已确认批次，避免把本轮没能收集的刚体当作退订。
    S.bContactsReady = KeepRigidBodies(Demand);
    if (!S.bContactsReady) return false;

    S.Queue.UpdateOrder(Demand.Ordered());
    return true;
}

void AGHHomeScene::SyncActiveChunks()
{
    // 地形可以留在缓存圈。树干和固定件只引用本轮已安装的必需块、核心块和活跃块，包括空块。
    TSet<FChunkKey> Next;
    TArray<FChunkKey> Changed;
    for (const auto& Request : Streaming->Queue.Order)
    {
        if (!Request.Priority.requires_installation()) break;
        const auto* Slot = Streaming->Queue.Find(Request.Key);
        if (!Slot || !Slot->bInstalled) continue;
        Next.Add(Request.Key);
        if (!ActiveChunks.Contains(Request.Key)) Changed.Add(Request.Key);
    }
    for (const auto Key : ActiveChunks)
        if (!Next.Contains(Key)) Changed.Add(Key);
    if (!Changed.IsEmpty())
    {
        ActiveChunks = MoveTemp(Next);
        // 首次入场在 FinishStart 统一恢复，包括记录已经到达的动态组。
        if (bLoading) return;
        const bool bTreesChanged = SyncTrees(Changed);
        if (!bReady) return;
        if (!State->Planet().Structures().SyncActiveBuildings(*this, Changed)) return FailBuildingCollision();
        State->Planet().RefreshRegions(Changed);
        if (bTreesChanged) RefreshFloors();
    }
}

void AGHHomeScene::FailStreaming()
{
    const bool bNotify = bLoading;
    bLoading = bReady = false;
    SetActorTickEnabled(false);
    State->Planet().Fail(INVTEXT("地形区块无法生成或安装，请重新连接服务器。"));
    if (bNotify) State->Planet().OnGenerated.Broadcast();
}

void AGHHomeScene::TickStreaming()
{
    if (!Streaming || !State.IsValid() || State->Planet().Scene() != this || (!bLoading && !bReady)) return;
    auto& S = *Streaming;
    const double Now = GetWorld()->GetTimeSeconds();
    const bool bRefresh = Now >= S.NextDemand;
    if (bRefresh)
    {
        S.NextDemand = Now + .15;
        // 无效输入不覆盖上一轮安全区域，下一次重新收集。
        if (!UpdateDemand()) return;
    }
    auto& Queue = S.Queue;
    if (!Queue.Receive()) return FailStreaming();
    if (Queue.IsIdle() && !bLoading) return;

    // 单次碰撞烹制不可中断，在块之间同时检查时间与数量。
    const double StartTime = FPlatformTime::Seconds();
    constexpr int32 ChunksPerFrame = 6;
    int32 Remaining = ChunksPerFrame;
    TArray<FChunkKey, TInlineAllocator<ChunksPerFrame>> Added;
    const auto HasBudget = [&] { return Remaining > 0 && FPlatformTime::Seconds() - StartTime < .002; };
    for (const auto& Request : Queue.Order)
    {
        if (!Request.Priority.requires_installation() || !HasBudget()) break;
        auto Mesh = Queue.Take(Request.Key);
        if (!Mesh) continue;
        TArray<FChunkMesh> Batch;
        Batch.Add(MoveTemp(*Mesh));
        if (!InstallChunks(MoveTemp(Batch))) return FailStreaming();
        Added.Add(Request.Key);
        --Remaining;
    }
    const bool bInstalled = Remaining < ChunksPerFrame;
    if (bLoading) S.InstallMs += (FPlatformTime::Seconds() - StartTime) * 1000.;

    if (!Added.IsEmpty()) OnTerrainCoverage.Broadcast(Added, {});
    bool bRemoved = false;
    while (!Queue.Retire.IsEmpty() && HasBudget())
    {
        const auto Key = Queue.Retire.Pop(EAllowShrinking::No);
        if (S.PinnedUntil.Contains(Key)) continue;
        OnTerrainCoverage.Broadcast({}, MakeArrayView(&Key, 1));
        if (auto* Surface = Chunks.FindRef(Key).Get())
        {
            OnSurfaceRemoved.Broadcast(Key, *Surface);
            Surface->DestroyComponent();
            bRemoved = true;
        }
        Chunks.Remove(Key);
        Queue.Release(Key);
        --Remaining;
    }
    if (bRefresh || bInstalled || bRemoved) SyncActiveChunks();
    if (!bLoading && !bReady) return;
    Queue.Dispatch(*State->Planet().Terrain());
    if (!bLoading) return;
    for (const auto Key : S.Restore)
        if (!ChunkInstalled(Key)) return;
    uint32 MeshCRC = 0;
    if (!Queue.Digest(S.Plateau.Keys, true, InitialPlateauCRC) || !Queue.Digest(S.Plateau.Keys, false, MeshCRC)) return;
    S.Restore.Reset();
    S.NextDemand = 0.;
    int32 Surfaces = 0;
    for (const auto Key : S.Plateau.Keys)
        if (Queue.Find(Key)->bHasSurface) ++Surfaces;
    FinishStart(MeshCRC, Surfaces, S.StartTime, S.InstallMs, S.bReopen);
}
