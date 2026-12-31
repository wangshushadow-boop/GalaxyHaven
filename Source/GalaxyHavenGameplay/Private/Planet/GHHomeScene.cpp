#include "Planet/GHHomeScene.h"
#include "PhysicsEngine/BodySetup.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildBaseline.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHFallenRock.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "HAL/PlatformMemory.h"
#include "Misc/App.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

AGHHomeScene::AGHHomeScene()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void AGHHomeScene::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
#if WITH_DEV_AUTOMATION_TESTS
    const bool bSample = bReady && State.IsValid() && State->HasAuthority() && FApp::IsUnattended() &&
        GetWorld()->GetTimeSeconds() >= NextPerfSample;
    const double Start = bSample ? FPlatformTime::Seconds() : 0.;
#endif
    TickStreaming();
#if WITH_DEV_AUTOMATION_TESTS
    if (bSample && bReady)
    {
        const double StreamMs = (FPlatformTime::Seconds() - Start) * 1000.;
        NextPerfSample = GetWorld()->GetTimeSeconds() + 5.;
        const auto& G = State->GetChart().Generation;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf stream id=%s diameter_m=%d frame_ms=%.3f stream_ms=%.3f active=%d chunks=%d trunks=%d process_mib=%.2f"),
            *G.PlanetId, G.DiameterM, DeltaSeconds * 1000., StreamMs, ActiveChunks.Num(), Chunks.Num(), Trunks.Num(),
            FPlatformMemory::GetStats().UsedPhysical / (1024. * 1024.));
    }
#endif
    if (bStepStructures && bReady) StepStructures(DeltaSeconds);
}

void AGHHomeScene::FinishStart(uint32 MeshCRC, int32 Surfaces, double StartTime, double InstallMs, bool bReopen)
{
    bLoading = false;
    bReady = true;
    const double TreeStart = FPlatformTime::Seconds();
    if (State->HasAuthority()) State->Planet().FinishRoots(*this);
    SyncTrees();
    const double TreeMs = (FPlatformTime::Seconds() - TreeStart) * 1000.;
    if (bReady)
    {
        TArray<AGHFallenRock*> Spawned;
        if (!SpawnRocks(State->Planet().Terrain()->Rocks().Num(), Spawned, [] { return true; }))
        {
            bReady = false;
            State->Planet().Fail(INVTEXT("家园落石恢复失败，请重新连接服务器。"));
        }
        else
        {
            ReleaseRocks(Spawned);
            if (!State->Planet().Structures().RestoreScene(*this)) FailBuildingCollision();
        }
    }
    if (bReady && State->HasAuthority() && !AGHFieldStation::Prepare(*GetWorld()))
    {
        bReady = false;
        State->Planet().Fail(INVTEXT("星球公共站点初始化失败，请重新连接。"));
    }
    if (bReady)
    {
        State->Planet().RefreshRegions({});
        OnTreeSlotsChanged.Broadcast({});
        // 日志只比较固定台地区。每个连接的实际入场区域另行核对。
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven home ready: radius=%.0fm chunks=%d crc=%08x mesh=%08x"),
            State->Planet().Terrain()->Radius(), Surfaces, InitialPlateauCRC, MeshCRC);
        const double SceneMs = (FPlatformTime::Seconds() - StartTime) * 1000.;
        const auto& G = State->GetChart().Generation;
        const auto Memory = FPlatformMemory::GetStats();
        constexpr double MiB = 1024. * 1024.;
        const auto Field = State->Planet().Terrain();
        int32 Living = 0;
        for (const auto& Tree : Field->Trees())
            if (!Field->TreeRemoved(Tree.Id)) ++Living;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf scene id=%s diameter_m=%d seed=%u side=%s reopen=%d rev=%d chunks=%d trunks=%d living=%d scene_ms=%.3f install_ms=%.3f tree_ms=%.3f process_mib=%.2f process_peak_mib=%.2f"),
            *G.PlanetId, G.DiameterM, G.TerrainSeed, State->HasAuthority() ? TEXT("server") : TEXT("client"),
            int32(bReopen), State->Planet().Revision(), Chunks.Num(), Trunks.Num(), Living,
            SceneMs, InstallMs, TreeMs, Memory.UsedPhysical / MiB, Memory.PeakUsedPhysical / MiB);
    }
    State->Planet().OnGenerated.Broadcast();
}

AGHPlanetCharacter* AGHHomeScene::Land(APlayerController& Player)
{
    if (!bReady || !State.IsValid() || !State->HasAuthority() || Player.GetWorld() != GetWorld()) return nullptr;
    if (auto* Existing = Cast<AGHPlanetCharacter>(Player.GetPawn()))
        return PreviousPawns.Contains(Existing) ? Existing : nullptr;
    const auto Center = LandingCenter(Player);
    if (!Center || !AGHFieldStation::Ready(*GetWorld())) return nullptr;
    APawn* Previous = Player.GetPawn();
    auto* Walker = AGHPlanetCharacter::Land(Player, State->Planet(), *Center);
    if (Walker)
    {
        // 大厅可一直有人在线，往返旅客的旧角色不等场景关闭才清理。
        for (auto It = PreviousPawns.CreateIterator(); It; ++It)
            if (!It.Key().IsValid()) It.RemoveCurrent();
        PreviousPawns.Add(Walker, Previous);
    }
    return Walker;
}

void AGHHomeScene::EndPlay(const EEndPlayReason::Type Reason)
{
    bReady = bLoading = false;
    if (State.IsValid()) State->Planet().RefreshRegions({});
    Streaming.Reset();
    if (Reason == EEndPlayReason::Destroyed)
    {
        for (const auto& Pair : PreviousPawns)
        {
            auto* Walker = Pair.Key.Get();
            if (!Walker) continue;
            if (auto* Controller = Walker->GetController())
            {
                if (Pair.Value.IsValid()) Controller->Possess(Pair.Value.Get());
                else Controller->UnPossess();
            }
            Walker->Destroy();
        }
        for (const auto& Rock : Rocks)
            if (Rock.IsValid()) Rock->Destroy();
        // 关闭服务端场景时清除独立的复制刚体。销毁回调会移除映射，先取出本次场景的记录。
        auto Groups = MoveTemp(Debris);
        for (const auto& Pair : Groups)
            if (Pair.Value.IsValid() && Pair.Value->HasAuthority()) Pair.Value->Destroy();
    }
    Super::EndPlay(Reason);
}

void AGHHomeScene::RefreshTerrain(const TArray<FIntVector>& Dirty)
{
    if (!bReady || !State.IsValid() || Dirty.IsEmpty()) return;
    // 远处只更新改动表。丢弃旧请求和预取，避免快照把全星球的施工区都装进场景。
    InvalidateChunks(Dirty);
    TArray<FIntVector> Resident;
    for (const auto Key : Dirty)
        if (TerrainInstalled(Key)) Resident.Add(Key);
    if (!Resident.IsEmpty() && InstallChunks(GH::Planet::BuildChunks(*State->Planet().Terrain(), MoveTemp(Resident))))
        RefreshFloors();
}

void AGHHomeScene::RefreshFloors()
{
    for (auto* Pawn : TActorRange<AGHPlanetCharacter>(GetWorld()))
        Pawn->GetCharacterMovement()->bForceNextFloorCheck = true;
}

bool AGHHomeScene::InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built)
{
    // 整批通过后才能撤下旧组件。无表面是有效结果，失败则保留原碰撞并停止放行。
    if (!GH::Planet::ChunksComplete(Built))
    {
        bReady = false;
        State->Planet().Fail(INVTEXT("地形区块生成失败，请重新连接服务器。"));
        return false;
    }
    // 同一帧内更新小块网格和碰撞，下一次射线和角色落地都使用新表面。
    for (auto& Chunk : Built)
    {
        auto* Surface = Chunks.FindRef(Chunk.Key).Get();
        if (Chunk.Result == GH::Planet::EChunkResult::Empty)
        {
            if (Surface)
            {
                OnSurfaceRemoved.Broadcast(Chunk.Key, *Surface);
                Surface->DestroyComponent();
            }
            Chunks.Remove(Chunk.Key);
            RecordInstalled(Chunk);
            continue;
        }
        if (!Surface)
        {
            Surface = GH::Planet::NewHomeSurface(*this);
            Chunks.Add(Chunk.Key, Surface);
        }
        OnSurfaceBuilt.Broadcast(*Surface, Chunk.Mesh, FIntVector(0));
        Surface->SetMesh(MoveTemp(Chunk.Mesh));
        if (!Surface->IsRegistered()) Surface->RegisterComponent();
        if (!Surface->IsRegistered() || !Surface->IsPhysicsStateCreated() || !Surface->IsCollisionEnabled())
        {
            bReady = false;
            State->Planet().Fail(INVTEXT("地形区块碰撞创建失败，请重新连接服务器。"));
            return false;
        }
        RecordInstalled(Chunk);
    }

    // 先替换旧地表碰撞，再激活失去支撑的刚体，以免与原岩层相互穿透。
    for (const auto& Actor : Rocks)
    {
        if (!Actor.IsValid()) continue;
        auto* Body = CastChecked<UPrimitiveComponent>(Actor->GetRootComponent());
        const auto Bounds = Body->Bounds.GetBox().ExpandBy(10);
        if (Built.ContainsByPredicate([&](const auto& Chunk)
        {
            return GH::Planet::FHomeTerrain::IntersectsChunk(State->Planet().Frame(), Chunk.Key, Bounds);
        }) && Body->IsSimulatingPhysics()) Body->WakeAllRigidBodies();
    }
    return true;
}

bool AGHHomeScene::SpawnRocks(int32 Count, TArray<AGHFallenRock*>& Spawned, TFunctionRef<bool()> Commit)
{
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    Spawned.Reserve(Count);
    for (int32 I = 0; I < Count; ++I)
    {
        auto* Actor = GetWorld()->SpawnActor<AGHFallenRock>(Spawn);
        if (!Actor) break;
        Spawned.Add(Actor);
    }
    if (Spawned.Num() == Count && Commit()) return true;
    for (auto* Pending : Spawned) Pending->Destroy();
    Spawned.Reset();
    return false;
}

void AGHHomeScene::ReleaseRocks(TConstArrayView<AGHFallenRock*> Spawned)
{
    const auto& Fallen = State->Planet().Terrain()->Rocks();
    check(Rocks.Num() + Spawned.Num() == Fallen.Num());
    for (auto* Actor : Spawned)
    {
        Actor->Start(Fallen[Rocks.Num()], State->Planet().Revision());
        Rocks.Add(Actor);
        TrackContact(*Actor);
    }
}

AGHBuildingDebris* AGHHomeScene::FindDebris(int32 GroupId) const
{
    return Debris.FindRef(GroupId).Get();
}

void AGHHomeScene::FailBuildingCollision()
{
    bReady = false;
    UE_LOG(LogTemp, Error, TEXT("GalaxyHaven home building collision failed"));
    State->Planet().Fail(INVTEXT("家园建筑碰撞创建失败，请重新连接服务器。"));
}

void AGHHomeScene::RemoveBuilding(UGHBuildingBox& Box)
{
    const auto Attached = Box.GetAttachChildren();
    for (USceneComponent* Child : Attached) Child->DestroyComponent();
    Box.DestroyComponent();
}

UGHBuildingBox* AGHHomeScene::MakeStockBody(const GH::Building::FPiece& Part)
{
#if WITH_DEV_AUTOMATION_TESTS
    using namespace GH::Building::Baseline;
    FStage MakeTime(&FSample::MakeBody);
#endif
    UGHBuildingBox* Root = nullptr;
    const auto Pose = Part.Pose();
    for (int32 I = 0; I < Part.BoxCount(); ++I)
    {
        const FBox Shape = Part.LocalBox(I);
        auto* Box = NewObject<UGHBuildingBox>(this);
        Box->SetMobility(EComponentMobility::Static);
        if (Root) Box->SetupAttachment(Root);
        else Root = Box;
        Box->SetWorldTransform(FTransform(Pose.GetRotation(),Pose.TransformPosition(Shape.GetCenter())));
        Box->InitBoxExtent(Shape.GetExtent());
        Box->SetCollisionObjectType(ECC_WorldDynamic);
        // 只在暂存阶段忽略碰撞。整笔提交后仍由实体盒阻挡人物、射线和物理物体。
        Box->SetCollisionResponseToAllChannels(ECR_Ignore);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Box->SetGenerateOverlapEvents(false);
#if WITH_DEV_AUTOMATION_TESTS
        if (FSample::Current) ++FSample::Current->Boxes;
        FStage RegisterTime(&FSample::RegisterBox);
#endif
        Box->RegisterComponent();
#if WITH_DEV_AUTOMATION_TESTS
        RegisterTime.Stop();
#endif
        const auto* Setup = Box->GetBodySetup();
        if (!Box->IsRegistered() || !Setup || !Setup->AggGeom.GetElementCount() ||
            !Box->GetBodyInstance() || !Box->GetBodyInstance()->IsValidBodyInstance())
        {
            RemoveBuilding(*Root);
            return nullptr;
        }
    }
    return Root;
}

void AGHHomeScene::ActivateBuilding(UGHBuildingBox& Root, int32 Index)
{
#if WITH_DEV_AUTOMATION_TESTS
    using namespace GH::Building::Baseline;
    FStage EnableTime(&FSample::EnableBody);
#endif
    const auto Enable = [Index](UGHBuildingBox& Box)
    {
        Box.SetCollisionResponseToAllChannels(ECR_Block);
        Box.Bind(Index);
    };
    Enable(Root);
    for (USceneComponent* Child : Root.GetAttachChildren())
        if (auto* Box = Cast<UGHBuildingBox>(Child)) Enable(*Box);
}

void AGHHomeScene::SyncDebris(const TSet<int32>* Groups)
{
    // 刚体和建筑版本可能先后到达，包含尚未激活的组。
    if (Groups && Groups->IsEmpty()) return;
    for (auto* Group : TActorRange<AGHBuildingDebris>(GetWorld()))
        if (!Groups || Groups->Contains(Group->GetGroupId())) Group->Reconcile(*this);
}
