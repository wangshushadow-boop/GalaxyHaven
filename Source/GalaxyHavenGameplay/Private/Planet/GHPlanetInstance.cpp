#include "Planet/GHPlanetInstance.h"
#include "Algo/BinarySearch.h"
#include "Building/GHHomeBuilding.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCatalog.h"

void UGHPlanetInstance::LogUpdate(const TCHAR* Operation, double Start, int32 Chunks, int32 Samples, int32 Trees) const
{
    if (!ActiveNode) return;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf update id=%s diameter_m=%d side=%s op=%s rev=%d chunks=%d samples=%d trees_removed=%d update_ms=%.3f"),
        *ActiveNode->Id, ActiveNode->DiameterM, GetOwner()->HasAuthority() ? TEXT("server") : TEXT("client"),
        Operation, Revision(), Chunks, Samples, Trees, (FPlatformTime::Seconds() - Start) * 1000.);
}

void UGHPlanetInstance::Initialize(const FGHGalaxyChart& Chart, TSharedPtr<GH::Planet::FHomeTerrain> Field)
{
    if (HomeTerrain || Chart.bFailed || Chart.Planets.IsEmpty()) return;
    const auto& G = Chart.Generation;
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Definition = Catalog->Find(G.PlanetId);
    const auto Node = Definition ? Chart.LandingNode(*Definition) : TOptional<FGHChartPlanet>();
    // 专服构建耗时已计入 select_ms，客户端独立校验并重建获选地形。
    const bool bAuthority = GetOwner()->HasAuthority();
    double FieldMs = 0.;
    if (Node && !bAuthority)
    {
        const double FieldStart = FPlatformTime::Seconds();
        Field = GH::Planet::FHomeTerrain::Create(G);
        FieldMs = (FPlatformTime::Seconds() - FieldStart) * 1000.;
    }
    if (!Node || !Field || Chart.Streaming != *Catalog->Policy(Definition->Streaming))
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
    ActiveNode = Node;
    SiteRole = Definition->Role;
    StreamingRadii = Chart.Streaming;
    HomeTerrain = MoveTemp(Field);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf field id=%s diameter_m=%d seed=%u side=%s field_ms=%.3f"),
        *G.PlanetId, G.DiameterM, G.TerrainSeed, bAuthority ? TEXT("server") : TEXT("client"), FieldMs);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet id=%s version=%d seed=%u diameter=%d template=%s config=%08x candidate=%d material=%08x landmarks=%08x environment=%08x trees=%d"),
        *G.PlanetId, G.GeneratorVersion, G.TerrainSeed, G.DiameterM, *G.TemplateId, G.ConfigCRC, G.Candidate,
        HomeTerrain->MaterialCRC(), HomeTerrain->LandmarkCRC(), HomeTerrain->EnvironmentCRC(), HomeTerrain->Trees().Num());
    if (GetNetMode() == NM_Client) Open();
}

AGHHomeScene* UGHPlanetInstance::Scene() const
{
    return HomeScene.Get();
}

AGHHomeScene* UGHPlanetInstance::Open()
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

void UGHPlanetInstance::Close()
{
    if (!GetOwner()->HasAuthority() || !HomeScene.IsValid()) return;
    // 空服才卸载场景。重开时恢复残件姿态，不清空地形、构件和同步历史。
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (auto* Player = It->Get(); Player && Player->GetNetConnection()) return;
    auto& Buildings = Structures();
    // 只保存已激活的刚体。即使后续施工安装失败也要保存，取消加载时没有实体可覆盖旧姿态。
    Buildings.CloseScene(*HomeScene);
    for (const auto& Rock : HomeScene->GetRocks())
        if (Rock.IsValid()) Rock->SaveMotion();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven home close terrain=%d build=%d samples=%d rocks=%d"),
        TerrainRevision, Buildings.Revision(), HomeTerrain->GetChanges().Num(), HomeTerrain->Rocks().Num());
    HomeScene->Destroy();
    HomeScene.Reset();
}

UGHBuildingState* UGHPlanetInstance::EditableStructures() const
{
    if (!GetOwner()->HasAuthority() || !HomeTerrain || !HomeScene.IsValid() || !HomeScene->IsReady()) return nullptr;
    auto& Buildings = Structures();
    return Buildings.IsReady() && Buildings.FootingsReady() && !Buildings.bCommitting ? &Buildings : nullptr;
}

TArray<FIntVector> UGHPlanetInstance::CommitBrush(const GH::Planet::FBrushPlan& Plan, TFunctionRef<bool()> Charge, FText* Feedback)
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
        // 坍塌可能超出笔刷半径。最终改动只要触及保护区就整笔拒绝。
        if (Role() != EGHPlanetRole::TestHome)
        {
            const auto& Sites = HomeTerrain->Landmarks();
            const double RadiusSq = FMath::Square(GH::Planet::SafeRadiusCm * .01);
            for (const auto& Change : Edit.Samples)
                if (Role() == EGHPlanetRole::Hub || FVector::DistSquared(FVector(Change.Key), Sites.Plateau) <= RadiusSq ||
                    Sites.InTrainingGround(FVector(Change.Key)))
                {
                    if (Feedback) *Feedback = INVTEXT("地形变化会影响保护区");
                    return false;
                }
        }
        // 在扣料和修改权威状态前完成本批构网。失败不撤下旧碰撞，也不触发地基复核。
        bool bReady = HomeScene->RequireEdit(Edit.Keys);
        bReady &= HomeScene->PrepareTrees(Edit.Samples, Roots);
        bReady &= Buildings->PrepareFootings(Edit.Samples);
        for (const auto& Rock : Edit.Rocks)
        {
            const FTransform Pose(Frame().ToWorld(FVector(Rock->Origin)));
            bReady &= HomeScene->EnsureArea(Rock->WorldBounds(Pose), GH::Planet::ContactMarginCm);
        }
        if (!bReady)
        {
            if (Feedback) *Feedback = GH::Building::PlacementMessage(GH::Building::EPlacement::Pending);
            return false;
        }
        Built = GH::Planet::BuildChunks(*HomeTerrain, Edit.Keys, &Edit.Samples);
        if (!GH::Planet::ChunksComplete(Built) || !HomeScene->SpawnRocks(Edit.Rocks.Num(), Spawned)) return false;
        if (Charge()) return true;
        for (auto* Pending : Spawned) Pending->Destroy();
        return false;
    });
    if (Dirty.IsEmpty()) return {};
    ++TerrainRevision;
    for (const auto Key : Dirty) GroundChunks.FindOrAdd(Key).Revision = TerrainRevision;
    PendingRoots = MoveTemp(Roots);
    // 缓存和在途结果先失效。已构好的本次权威施工网格可以直接安装。
    HomeScene->InvalidateChunks(Dirty);
    if (!HomeScene->InstallChunks(MoveTemp(Built)))
    {
        GroundHistory.Record(TerrainRevision, FBox(ForceInit));
        // 本笔已结算，安装失败的场景停止使用。保留权威记录供重开恢复，不激活暂存刚体。
        for (auto* Pending : Spawned) Pending->Destroy();
        Buildings->RefreshFootings(Dirty, Points);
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
        Buildings->RefreshFootings(Dirty, Points);
    }
    LogUpdate(TEXT("brush"), Start, Dirty.Num(), Points.Num(), Uprooted.Num());
    return Dirty;
}

TArray<int32> UGHPlanetInstance::FinishRoots(AGHHomeScene& Scene)
{
    if (!PendingRoots.IsEmpty()) MarkChanged();
    auto Uprooted = Scene.UnsupportedTrees(PendingRoots);
    RecordTrees(Uprooted);
    PendingRoots.Reset();
    return Uprooted;
}

bool UGHPlanetInstance::ChopTree(int32 TreeId, TFunctionRef<bool()> Charge)
{
    const double Start = FPlatformTime::Seconds();
    auto* Buildings = EditableStructures();
    if (!Buildings || TerrainRevision == MAX_int32 || !HomeScene->IsTreeActive(TreeId) ||
        HomeTerrain->TreeRemoved(TreeId)) return false;
    const auto Trees = HomeTerrain->Trees();
    const int32 Slot = Algo::BinarySearchBy(Trees, TreeId, &GH::Planet::FTree::Id);
    if (Slot == INDEX_NONE || GH::Planet::Protected(*GetWorld(), Frame().ToWorld(Trees[Slot].RootM))) return false;
    TGuardValue<bool> Lock(Buildings->bCommitting, true);
    if (!Charge()) return false;
    ++TerrainRevision;
    RecordTrees(MakeArrayView(&TreeId, 1));
    RecordGroundChange({}, MakeArrayView(&TreeId, 1));
    HomeScene->RemoveTrees(MakeArrayView(&TreeId, 1));
    HomeScene->RefreshFloors();
    LogUpdate(TEXT("chop"), Start, 0, 0, 1);
    return true;
}

bool UGHPlanetInstance::ChipRock(AGHFallenRock& Rock, FVector Point, double Radius)
{
    auto* Buildings = EditableStructures();
    if (!Buildings || TerrainRevision == MAX_int32 || !Rock.HasAuthority() || Point.ContainsNaN() ||
        GH::Planet::Protected(*GetWorld(), Point, Radius)) return false;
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
    const FBox Bounds = Rock.GetComponentsBoundingBox();
    GroundHistory.Record(TerrainRevision, Bounds);
    // 即使没有格点改动，原岩块覆盖的区域也需要重新核对刚体。
    if (const auto Range = GH::Planet::FChunkBox::FromWorld(Frame(), Bounds))
        Range->Visit([this](FIntVector Key) { GroundChunks.FindOrAdd(Key).Revision = TerrainRevision; });
    HomeScene->ReleaseRocks(Spawned);
    Rock.Destroy();
    LogUpdate(TEXT("chip"), Start, 0, 0, 0);
    return true;
}
