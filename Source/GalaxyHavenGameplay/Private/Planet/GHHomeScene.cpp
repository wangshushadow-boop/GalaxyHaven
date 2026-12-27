#include "Planet/GHHomeScene.h"
#include "PhysicsEngine/BodySetup.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildBaseline.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHFallenRock.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Async/Async.h"
#include "HAL/PlatformMemory.h"
#include "Misc/Crc.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

using GH::Planet::HomeCenter;

void AGHHomeScene::Start(AGHGalaxyGameState& OwnerState, bool bReopen)
{
    State = &OwnerState;
    const double SceneStart = FPlatformTime::Seconds();
    // 工作线程只持有地形副本。提前离开后丢弃旧结果，不影响下一次进入。
    Async(EAsyncExecution::ThreadPool, [Weak = TWeakObjectPtr<AGHHomeScene>(this), SceneStart, bReopen,
        Field = *OwnerState.Home().Terrain()]
    {
        auto Built = GH::Planet::BuildChunks(Field, Field.Chunks());
        // 按固定的区块、顶点与三角形顺序校验几何。忽略浮点尾差和仅在客户端生成的颜色。
        uint32 CRC = 0;
        for (const auto& Chunk : Built)
        {
            CRC = FCrc::MemCrc32(&Chunk.Key, sizeof(Chunk.Key), CRC);
            for (int32 Index : Chunk.Mesh.VertexIndicesItr())
            {
                const FVector V = Chunk.Mesh.GetVertex(Index) * 10.;
                const FIntVector Millimeters(FMath::RoundToInt(V.X), FMath::RoundToInt(V.Y), FMath::RoundToInt(V.Z));
                CRC = FCrc::MemCrc32(&Millimeters, sizeof(Millimeters), CRC);
            }
            for (int32 Index : Chunk.Mesh.TriangleIndicesItr())
            {
                const auto Triangle = Chunk.Mesh.GetTriangle(Index);
                CRC = FCrc::MemCrc32(&Triangle, sizeof(Triangle), CRC);
            }
        }
        AsyncTask(ENamedThreads::GameThread, [Weak, CRC, SceneStart, bReopen, Built = MoveTemp(Built)]() mutable
        {
            auto* Scene = Weak.Get();
            if (!Scene || !Scene->State.IsValid() || Scene->State->Home().Scene() != Scene) return;
            Scene->bLoading = false;
            const double InstallStart = FPlatformTime::Seconds();
            Scene->InstallChunks(MoveTemp(Built));
            const double TreeStart = FPlatformTime::Seconds();
            Scene->bReady = !Scene->Chunks.IsEmpty();
            if (Scene->bReady) Scene->SyncTrees();
            const double TreeMs = (FPlatformTime::Seconds() - TreeStart) * 1000.;
            if (Scene->bReady)
            {
                // 新玩家先生成未编辑的地表，再按地形版本追平。重开后的实际网格可能已被开挖。
                Scene->SurfaceCRC = Scene->State->Home().SurfaceBaseline(CRC);
                TArray<AGHFallenRock*> Spawned;
                if (!Scene->SpawnRocks(Scene->State->Home().Terrain()->Rocks().Num(), Spawned))
                {
                    Scene->bReady = false;
                    Scene->State->Home().Fail(INVTEXT("家园落石恢复失败，请重新连接服务器。"));
                }
                else
                {
                    Scene->ReleaseRocks(Spawned);
                    if (!Scene->State->Structures().RestoreScene(*Scene))
                        Scene->FailBuildingCollision();
                    else
                        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven home ready: radius=%.0fm chunks=%d crc=%08x mesh=%08x"),
                            Scene->State->Home().Terrain()->Radius(), Scene->Chunks.Num(), Scene->SurfaceCRC, CRC);
                }
            }
            if (Scene->bReady)
            {
                Scene->OnVegetationChanged.Broadcast();
                // 场景耗时含后台排队、网格校验和前台安装。峰值是进程自启动以来的高水位。
                const double SceneMs = (FPlatformTime::Seconds() - SceneStart) * 1000.;
                const auto& G = Scene->State->GetChart().Generation;
                const auto Memory = FPlatformMemory::GetStats();
                constexpr double MiB = 1024. * 1024.;
                UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf scene id=%s diameter_m=%d seed=%u side=%s reopen=%d rev=%d chunks=%d trunks=%d scene_ms=%.3f install_ms=%.3f tree_ms=%.3f process_mib=%.2f process_peak_mib=%.2f"),
                    *G.PlanetId, G.DiameterM, G.TerrainSeed, Scene->State->HasAuthority() ? TEXT("server") : TEXT("client"),
                    int32(bReopen), Scene->State->Home().Revision(), Scene->Chunks.Num(), Scene->Trunks.Num(),
                    SceneMs, (TreeStart - InstallStart) * 1000., TreeMs, Memory.UsedPhysical / MiB, Memory.PeakUsedPhysical / MiB);
            }
            Scene->State->Home().OnGenerated.Broadcast();
        });
    });
}

AGHPlanetCharacter* AGHHomeScene::Land(APlayerController& Player)
{
    if (!bReady || !State.IsValid() || !State->HasAuthority() || Player.GetWorld() != GetWorld()) return nullptr;
    if (auto* Existing = Cast<AGHPlanetCharacter>(Player.GetPawn()))
        return PreviousPawns.Contains(Existing) ? Existing : nullptr;
    APawn* Previous = Player.GetPawn();
    auto* Walker = AGHPlanetCharacter::Land(Player, *State->Home().Terrain());
    if (Walker) PreviousPawns.Add(Walker, Previous);
    return Walker;
}

void AGHHomeScene::EndPlay(const EEndPlayReason::Type Reason)
{
    bReady = bLoading = false;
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
    InstallChunks(GH::Planet::BuildChunks(*State->Home().Terrain(), Dirty));
    RefreshFloors();
}

void AGHHomeScene::RefreshFloors()
{
    for (auto* Pawn : TActorRange<AGHPlanetCharacter>(GetWorld()))
        Pawn->GetCharacterMovement()->bForceNextFloorCheck = true;
}

void AGHHomeScene::InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built)
{
    // 同一帧内更新小块网格和碰撞，下一次射线和角色落地都使用新表面。
    for (auto& Chunk : Built)
    {
        auto* Surface = Chunks.FindRef(Chunk.Key).Get();
        if (!Chunk.Mesh.TriangleCount())
        {
            if (Surface) Surface->DestroyComponent();
            Chunks.Remove(Chunk.Key);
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
    }

    // 先替换旧地表碰撞，再激活失去支撑的刚体，以免与原岩层相互穿透。
    for (const auto& Actor : Rocks)
    {
        if (!Actor.IsValid()) continue;
        auto* Body = CastChecked<UPrimitiveComponent>(Actor->GetRootComponent());
        const auto Bounds = Body->Bounds.GetBox().ExpandBy(10);
        if (Built.ContainsByPredicate([&](const auto& Chunk)
        {
            return GH::Planet::FHomeTerrain::IntersectsChunk(HomeCenter,Chunk.Key,Bounds);
        })) Body->WakeAllRigidBodies();
    }
}

bool AGHHomeScene::SpawnRocks(int32 Count, TArray<AGHFallenRock*>& Spawned)
{
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    Spawned.Reserve(Count);
    for (int32 I = 0; I < Count; ++I)
    {
        auto* Actor = GetWorld()->SpawnActor<AGHFallenRock>(Spawn);
        if (!Actor)
        {
            for (auto* Pending : Spawned) Pending->Destroy();
            Spawned.Reset();
            return false;
        }
        Spawned.Add(Actor);
    }
    return true;
}

void AGHHomeScene::ReleaseRocks(TConstArrayView<AGHFallenRock*> Spawned)
{
    const auto& Fallen = State->Home().Terrain()->Rocks();
    check(Rocks.Num() + Spawned.Num() == Fallen.Num());
    for (auto* Actor : Spawned)
    {
        Actor->Start(Fallen[Rocks.Num()], State->Home().Revision());
        Rocks.Add(Actor);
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
    State->Home().Fail(INVTEXT("家园建筑碰撞创建失败，请重新连接服务器。"));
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
