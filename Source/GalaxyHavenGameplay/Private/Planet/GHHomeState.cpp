#include "Planet/GHHomeState.h"
#include "Algo/BinarySearch.h"
#include "Building/GHHomeBuilding.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "EngineUtils.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"

namespace
{
    // 仅记录实际提交的更新。专服从提交阶段起算，客户端从收到完整修订起算。
    void LogPlanetUpdate(const UGHHomeState& Home, const TCHAR* Operation, double Start,
        int32 Chunks, int32 Samples, int32 Trees)
    {
        const auto& Planet = Home.Planet();
        if (!Planet) return;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf update id=%s diameter_m=%d side=%s op=%s rev=%d chunks=%d samples=%d trees_removed=%d update_ms=%.3f"),
            *Planet->Id, Planet->DiameterM, Home.GetOwner()->HasAuthority() ? TEXT("server") : TEXT("client"),
            Operation, Home.Revision(), Chunks, Samples, Trees, (FPlatformTime::Seconds() - Start) * 1000.);
    }
}

void UGHHomeState::Initialize(const FGHGalaxyChart& Chart)
{
    if (HomeTerrain || Chart.bFailed || Chart.Planets.IsEmpty()) return;
    const auto& G = Chart.Generation;
    const bool bHome = G.PlanetId == TEXT("H1");
    const auto* Node = Chart.Planets.FindByPredicate([&](const auto& P) { return P.Id == G.PlanetId; });
    const int32 Previous = Chart.Planets.IndexOfByPredicate([](const auto& P) { return P.Id == TEXT("C"); });
    const double FieldStart = FPlatformTime::Seconds();
    auto Field = GH::Planet::FHomeTerrain::Create(G);
    const double FieldMs = (FPlatformTime::Seconds() - FieldStart) * 1000.;
    if (!Field || Previous == INDEX_NONE ||
        (bHome ? Node != nullptr || Chart.HomePosition.ContainsNaN() :
            !Node || Node->DiameterM != G.DiameterM || Node->Position.ContainsNaN() || Node->Previous != Previous))
    {
        Fail(NSLOCTEXT("GHPlanet", "Version", "星球生成参数不兼容，请更新客户端。"));
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
    {
        const auto T = GH::Building::Tuning(*GetWorld());
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven placement tuning depth=%.2f,%.2f skin=%.2f snap=%.2f,%.2f"),
            T.FreeDepthCm, T.SnapDepthCm, T.ContactSkinCm, T.SnapEnterCm, T.SnapExitCm);
    }
#endif
    if (bHome)
    {
        LocalHome.Emplace();
        LocalHome->Id = G.PlanetId;
        LocalHome->Name = TEXT("共享星球");
        LocalHome->DiameterM = G.DiameterM;
        LocalHome->Position = Chart.HomePosition;
        LocalHome->Previous = Previous;
        LocalHome->bHome = true;
    }
    else LocalHome = *Node;
    HomeTerrain = MoveTemp(Field);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf field id=%s diameter_m=%d seed=%u side=%s field_ms=%.3f"),
        *G.PlanetId, G.DiameterM, G.TerrainSeed, GetOwner()->HasAuthority() ? TEXT("server") : TEXT("client"), FieldMs);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet id=%s version=%d seed=%u diameter=%d template=%s config=%08x candidate=%d material=%08x landmarks=%08x environment=%08x trees=%d"),
        *G.PlanetId, G.GeneratorVersion, G.TerrainSeed, G.DiameterM, *G.TemplateId, G.ConfigCRC, G.Candidate,
        HomeTerrain->MaterialCRC(), HomeTerrain->LandmarkCRC(), HomeTerrain->EnvironmentCRC(), HomeTerrain->Trees().Num());
    if (GetNetMode() == NM_Client) Open();
}

AGHHomeScene* UGHHomeState::Scene() const
{
    return HomeScene.Get();
}

AGHHomeScene* UGHHomeState::Open()
{
    if (!HomeTerrain || HomeScene.IsValid()) return Scene();
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    HomeScene = GetWorld()->SpawnActor<AGHHomeScene>(Spawn);
    if (HomeScene.IsValid())
    {
        if (GetOwner()->HasAuthority()) HomeError = FText::GetEmpty();
        HomeScene->Start(*CastChecked<AGHGalaxyGameState>(GetOwner()), bOpenedBefore);
        bOpenedBefore = true;
    }
    return Scene();
}

void UGHHomeState::Close()
{
    if (!GetOwner()->HasAuthority() || !HomeScene.IsValid()) return;
    // 空服才卸载场景。重开时恢复残件姿态，不清空地形、构件和同步历史。
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (auto* Player = It->Get(); Player && Player->GetNetConnection()) return;
    auto& Buildings = CastChecked<AGHGalaxyGameState>(GetOwner())->Structures();
    // 只保存已激活的刚体。即使后续施工安装失败也要保存，取消加载时没有实体可覆盖旧姿态。
    Buildings.CloseScene(*HomeScene);
    for (const auto& Rock : HomeScene->GetRocks())
        if (Rock.IsValid()) Rock->SaveMotion();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven home close terrain=%d build=%d samples=%d rocks=%d"),
        TerrainRevision, Buildings.Revision(), HomeTerrain->GetChanges().Num(), HomeTerrain->Rocks().Num());
    HomeScene->Destroy();
    HomeScene.Reset();
}

UGHBuildingState* UGHHomeState::EditableStructures() const
{
    if (!GetOwner()->HasAuthority() || !HomeTerrain || !HomeScene.IsValid() || !HomeScene->IsReady()) return nullptr;
    auto& Buildings = CastChecked<AGHGalaxyGameState>(GetOwner())->Structures();
    return Buildings.IsReady() && Buildings.FootingsReady() && !Buildings.bCommitting ? &Buildings : nullptr;
}

TArray<FIntVector> UGHHomeState::CommitBrush(const GH::Planet::FBrushPlan& Plan, TFunctionRef<bool()> Charge, FText* Feedback)
{
    auto* Buildings = EditableStructures();
    if (!Buildings || Buildings->Revision() == MAX_int32 || TerrainRevision == MAX_int32) return {};
    TGuardValue<bool> Lock(Buildings->bCommitting, true);
    TArray<AGHFallenRock*> Spawned;
    TSet<FIntVector> Points;
    TArray<int32> Roots;
    const double Start = FPlatformTime::Seconds();
    TArray<GH::Planet::FChunkMesh> Built;
    auto Dirty = HomeTerrain->CommitBrush(Plan, Points, [&](const GH::Planet::FChunkEdit& Edit)
    {
        // 在扣料和修改权威状态前完成本批构网。失败不撤下旧碰撞，也不触发地基复核。
        bool bReady = HomeScene->RequireEdit(Edit.Keys);
        bReady &= HomeScene->PrepareTrees(Edit.Samples, Roots);
        bReady &= Buildings->PrepareFootings(Edit.Samples);
        for (const auto& Bounds : Edit.RockBoundsCm)
            bReady &= HomeScene->EnsureArea(Bounds, GH::Planet::ContactMarginCm);
        if (!bReady)
        {
            if (Feedback) *Feedback = GH::Building::PlacementMessage(GH::Building::EPlacement::Pending);
            return false;
        }
        Built = GH::Planet::BuildChunks(*HomeTerrain, Edit.Keys, &Edit.Samples);
        if (!GH::Planet::ChunksComplete(Built) || !HomeScene->SpawnRocks(Edit.RockBoundsCm.Num(), Spawned)) return false;
        if (Charge()) return true;
        for (auto* Pending : Spawned) Pending->Destroy();
        return false;
    });
    if (Dirty.IsEmpty()) return {};
    ++TerrainRevision;
    PendingRoots = MoveTemp(Roots);
    // 缓存和在途结果先失效。已构好的本次权威施工网格可以直接安装。
    HomeScene->InvalidateChunks(Dirty);
    if (!HomeScene->InstallChunks(MoveTemp(Built)))
    {
        GroundHistory.Record(TerrainRevision, FBox(ForceInit));
        // 本笔已结算，安装失败的场景停止使用。保留权威记录供重开恢复，不激活暂存刚体。
        for (auto* Pending : Spawned) Pending->Destroy();
        Buildings->RefreshFootings(GH::Planet::HomeCenter, Dirty, Points);
        return Dirty;
    }
    HomeScene->RefreshFloors();
    // 树根按最终地表判定。掏空或坍塌造成的损失不额外结算木材。
    const auto Uprooted = FinishRoots(*HomeScene);
    RecordGroundChange(Dirty, Uprooted);
    HomeScene->RemoveTrees(Uprooted);
    HomeScene->ReleaseRocks(Spawned);
    // 地表和落石都已提交。只在本次复核期间允许结构模块提交连锁脱落。
    {
        TGuardValue<bool> AllowFootings(Buildings->bCommitting, false);
        Buildings->RefreshFootings(GH::Planet::HomeCenter, Dirty, Points);
    }
    HomeScene->OnTerrainEdited.Broadcast(Points, Uprooted);
    LogPlanetUpdate(*this, TEXT("brush"), Start, Dirty.Num(), Points.Num(), Uprooted.Num());
    return Dirty;
}

TArray<int32> UGHHomeState::FinishRoots(AGHHomeScene& Scene)
{
    auto Uprooted = Scene.UnsupportedTrees(PendingRoots);
    HomeTerrain->RemovedTrees.Append(Uprooted);
    PendingRoots.Reset();
    return Uprooted;
}

bool UGHHomeState::ChopTree(int32 TreeId, TFunctionRef<bool()> Charge)
{
    const double Start = FPlatformTime::Seconds();
    auto* Buildings = EditableStructures();
    if (!Buildings || TerrainRevision == MAX_int32 || !HomeScene->IsTreeActive(TreeId) ||
        HomeTerrain->TreeRemoved(TreeId)) return false;
    TGuardValue<bool> Lock(Buildings->bCommitting, true);
    if (!Charge()) return false;
    HomeTerrain->RemovedTrees.Add(TreeId);
    ++TerrainRevision;
    RecordGroundChange({}, MakeArrayView(&TreeId, 1));
    HomeScene->RemoveTrees(MakeArrayView(&TreeId, 1));
    HomeScene->RefreshFloors();
    HomeScene->OnTerrainEdited.Broadcast({}, MakeArrayView(&TreeId, 1));
    LogPlanetUpdate(*this, TEXT("chop"), Start, 0, 0, 1);
    return true;
}

bool UGHHomeState::ChipRock(AGHFallenRock& Rock, FVector Point, double Radius)
{
    auto* Buildings = EditableStructures();
    if (!Buildings || TerrainRevision == MAX_int32 || !Rock.HasAuthority() || Point.ContainsNaN()) return false;
    TGuardValue<bool> Lock(Buildings->bCommitting, true);
    auto& Actors = HomeScene->Rocks;
    auto& Fallen = HomeTerrain->Fallen;
    const int32 Index = Actors.IndexOfByPredicate([&Rock](const auto& Actor) { return Actor.Get() == &Rock; });
    if (Index == INDEX_NONE || Actors.Num() != Fallen.Num() || &Fallen[Index].Get() != Rock.GetRock()) return false;

    const double Start = FPlatformTime::Seconds();
    TArray<TSharedRef<GH::Planet::FFallenRock>> Parts;
    if (!Fallen[Index]->PlanChip(Rock.GetActorTransform().InverseTransformPosition(Point), Radius, Parts)) return false;

    // 先备齐所有刚体。生成失败时原碰撞、持久记录和场景索引均未改变。
    TArray<AGHFallenRock*> Spawned;
    if (!HomeScene->SpawnRocks(Parts.Num(), Spawned)) return false;

    // 先替换两份索引，再启用新碰撞。重开家园沿用分裂结果，不重复结算采矿产出。
    Rock.TransferMotion(Parts);
    Actors.RemoveAt(Index);
    Fallen.RemoveAt(Index);
    for (const auto& Part : Parts) Fallen.Add(Part);
    ++TerrainRevision;
    GroundHistory.Record(TerrainRevision, Rock.GetComponentsBoundingBox());
    HomeScene->ReleaseRocks(Spawned);
    Rock.Destroy();
    // 岩块分裂也改变碰撞。没有密度点变化时，仍须发布新的地形修订。
    HomeScene->OnTerrainEdited.Broadcast({}, {});
    LogPlanetUpdate(*this, TEXT("chip"), Start, 0, 0, 0);
    return true;
}

bool UGHHomeState::CanApplyTerrain(TConstArrayView<int32> RemovedTrees, int32 Base, int32 Revision) const
{
    if (GetOwner()->HasAuthority() || !HomeTerrain || !HomeScene.IsValid() || !HomeScene->IsReady() ||
        Revision < TerrainRevision || (Base != INDEX_NONE && (Base != TerrainRevision || Revision <= Base))) return false;
    // 地形和树木共用一笔修订。先校验整份有序编号，再修改本地现场。
    int32 Previous = INDEX_NONE;
    for (int32 Id : RemovedTrees)
    {
        if (Id <= Previous || Algo::BinarySearchBy(HomeTerrain->Trees(), Id, &GH::Planet::FTree::Id) == INDEX_NONE ||
            (Base != INDEX_NONE && HomeTerrain->TreeRemoved(Id))) return false;
        Previous = Id;
    }
    return true;
}

bool UGHHomeState::ApplyTerrain(const TMap<FIntVector, float>& Values,
    const TMap<FIntVector, GH::Inventory::EResource>& Fills, TConstArrayView<int32> RemovedTrees,
    int32 Base, int32 Revision)
{
    if (!CanApplyTerrain(RemovedTrees, Base, Revision)) return false;
    const double Start = FPlatformTime::Seconds();
    const auto Dirty = Base == INDEX_NONE ? HomeTerrain->ReplaceSnapshot(Values, Fills) : HomeTerrain->ApplyDelta(Values, Fills);
    if (Base == INDEX_NONE) HomeTerrain->RemovedTrees.Reset();
    for (int32 Id : RemovedTrees) HomeTerrain->RemovedTrees.Add(Id);
    HomeScene->RefreshTerrain(Dirty);
    if (!HomeScene->IsReady()) return false;
    if (Base == INDEX_NONE) HomeScene->SyncTrees();
    else HomeScene->RemoveTrees(RemovedTrees);
    if (!HomeScene->IsReady()) return false;
    TerrainRevision = Revision;
    if (Base == INDEX_NONE) HomeScene->OnTreeSlotsChanged.Broadcast({});
    // 动态刚体走独立的 Actor 通道，可能早于其下方被挖掉的地表到达。
    for (auto* Rock : TActorRange<AGHFallenRock>(GetWorld())) Rock->Reconcile();
    HomeScene->SyncDebris();
    LogPlanetUpdate(*this, Base == INDEX_NONE ? TEXT("snapshot") : TEXT("delta"), Start,
        Dirty.Num(), Values.Num(), RemovedTrees.Num());
    return true;
}
