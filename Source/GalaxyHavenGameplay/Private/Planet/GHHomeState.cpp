#include "Planet/GHHomeState.h"
#include "Building/GHHomeBuilding.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"

void UGHHomeState::Initialize(const FGHGalaxyChart& Chart)
{
    if (HomeTerrain || Chart.bFailed || Chart.Planets.IsEmpty()) return;
    if (Chart.GeneratorVersion != GH::Planet::FHomeTerrain::GeneratorVersion ||
        Chart.Home.DiameterM <= 0 || Chart.Home.Id.IsEmpty())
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
    LocalHome = Chart.Home;
    LocalHome->HomeSeed = Chart.TerrainSeed;
    HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(Chart.TerrainSeed, Chart.Home.DiameterM);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet id=%s version=%d seed=%u diameter=%d"),
        *Chart.Home.Id, Chart.GeneratorVersion, Chart.TerrainSeed, Chart.Home.DiameterM);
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
    if (HomeScene.IsValid()) HomeScene->Start(*CastChecked<AGHGalaxyGameState>(GetOwner()));
    return Scene();
}

void UGHHomeState::Close()
{
    if (!GetOwner()->HasAuthority() || !HomeScene.IsValid()) return;
    // 空服才卸载场景。重开时恢复残件姿态，不清空地形、构件和同步历史。
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (auto* Player = It->Get(); Player && Player->GetNetConnection()) return;
    if (HomeScene->IsReady()) CastChecked<AGHGalaxyGameState>(GetOwner())->Structures().SaveMotion(*HomeScene);
    HomeScene->Destroy();
    HomeScene.Reset();
}

uint32 UGHHomeState::SurfaceBaseline(uint32 Generated)
{
    if (!InitialSurfaceCRC.IsSet()) InitialSurfaceCRC = Generated;
    return InitialSurfaceCRC.GetValue();
}

TArray<FIntVector> UGHHomeState::CommitBrush(const GH::Planet::FBrushPlan& Plan, TFunctionRef<bool()> Charge)
{
    if (!GetOwner()->HasAuthority() || !HomeTerrain || !HomeScene.IsValid() || !HomeScene->IsReady() ||
        TerrainRevision == MAX_int32 || Plan.Samples.IsEmpty() || !Charge()) return {};
    TSet<FIntVector> Points;
    auto Dirty = HomeTerrain->CommitBrush(Plan, Points);
    ++TerrainRevision;
    HomeScene->RefreshTerrain(Dirty);
    HomeScene->OnTerrainEdited.Broadcast(Points);
    return Dirty;
}

bool UGHHomeState::ChipRock(AGHFallenRock& Rock, FVector Point, double Radius)
{
    if (!GetOwner()->HasAuthority() || !HomeTerrain || !HomeScene.IsValid() || !HomeScene->IsReady() ||
        !Rock.HasAuthority() || Point.ContainsNaN()) return false;
    auto& Actors = HomeScene->Rocks;
    auto& Fallen = HomeTerrain->Fallen;
    const int32 Index = Actors.IndexOfByPredicate([&Rock](const auto& Actor) { return Actor.Get() == &Rock; });
    if (Index == INDEX_NONE || Actors.Num() != Fallen.Num() || &Fallen[Index].Get() != Rock.GetRock()) return false;

    TArray<TSharedRef<GH::Planet::FFallenRock>> Parts;
    if (!Fallen[Index]->PlanChip(Rock.GetActorTransform().InverseTransformPosition(Point), Radius, Parts)) return false;

    // 先备齐所有刚体。生成失败时原碰撞、持久记录和场景索引均未改变。
    TArray<AGHFallenRock*> Spawned;
    Spawned.Reserve(Parts.Num());
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    for (int32 I = 0; I < Parts.Num(); ++I)
    {
        auto* Actor = GetWorld()->SpawnActor<AGHFallenRock>(Spawn);
        if (!Actor)
        {
            for (auto* Pending : Spawned) Pending->Destroy();
            return false;
        }
        Spawned.Add(Actor);
    }

    // 先替换两份索引，再启用新碰撞。重开家园沿用分裂结果，不重复结算采矿产出。
    Rock.TransferMotion(Parts);
    Actors.RemoveAt(Index);
    Fallen.RemoveAt(Index);
    for (int32 I = 0; I < Parts.Num(); ++I)
    {
        Fallen.Add(Parts[I]);
        Actors.Add(Spawned[I]);
    }
    for (int32 I = 0; I < Parts.Num(); ++I) Spawned[I]->Start(Parts[I]);
    Rock.Destroy();
    return true;
}

void UGHHomeState::ApplyDelta(const TMap<FIntVector, float>& Delta,
    const TMap<FIntVector, GH::Inventory::EResource>& Fills, int32 Revision)
{
    check(!GetOwner()->HasAuthority() && HomeTerrain && HomeScene.IsValid());
    const auto Dirty = HomeTerrain->ApplyDelta(Delta, Fills);
    HomeScene->RefreshTerrain(Dirty);
    // 分批接收时不能拿只更新了一部分的地面申请建造。
    TerrainRevision = Revision;
    if (Revision != INDEX_NONE) HomeScene->SyncDebris();
}
