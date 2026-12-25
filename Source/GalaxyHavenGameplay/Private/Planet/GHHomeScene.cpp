#include "Planet/GHHomeScene.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBlockGeometry.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHFallenRock.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Async/Async.h"
#include "Misc/Crc.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

using GH::Planet::HomeCenter;

void AGHHomeScene::Start(AGHGalaxyGameState& OwnerState)
{
    State = &OwnerState;
    // 工作线程只持有地形副本。提前离开后丢弃旧结果，不影响下一次进入。
    Async(EAsyncExecution::ThreadPool, [Weak = TWeakObjectPtr<AGHHomeScene>(this), Field = *OwnerState.HomeTerrain]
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
        AsyncTask(ENamedThreads::GameThread, [Weak, CRC, Built = MoveTemp(Built)]() mutable
        {
            auto* Scene = Weak.Get();
            if (!Scene || !Scene->State.IsValid() || Scene->State->GetHomeScene() != Scene) return;
            Scene->bLoading = false;
            Scene->InstallChunks(MoveTemp(Built));
            Scene->bReady = !Scene->Chunks.IsEmpty();
            if (Scene->bReady)
            {
                // 新玩家先生成未编辑的地表，再按地形版本追平。重开后的实际网格可能已被开挖。
                auto& Baseline = Scene->State->InitialSurfaceCRC;
                if (!Baseline.IsSet()) Baseline = CRC;
                Scene->SurfaceCRC = Baseline.GetValue();
                Scene->SyncBuildings();
                if (Scene->State->HasAuthority() && !Scene->RestoreDebris())
                {
                    Scene->bReady = false;
                    UE_LOG(LogTemp, Error, TEXT("GalaxyHaven home debris restore failed"));
                }
                else
                    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven home ready: radius=%.0fm chunks=%d crc=%08x mesh=%08x"),
                        Scene->State->HomeTerrain->Radius(), Scene->Chunks.Num(), Scene->SurfaceCRC, CRC);
            }
            Scene->State->OnHomeGenerationFinished.Broadcast();
        });
    });
}

AGHPlanetCharacter* AGHHomeScene::Land(APlayerController& Player)
{
    if (!bReady || !State.IsValid() || !State->HasAuthority() || Player.GetWorld() != GetWorld()) return nullptr;
    if (auto* Existing = Cast<AGHPlanetCharacter>(Player.GetPawn()))
        return PreviousPawns.Contains(Existing) ? Existing : nullptr;
    APawn* Previous = Player.GetPawn();
    auto* Walker = AGHPlanetCharacter::Land(Player, HomeCenter, State->HomeTerrain->Radius() * 100);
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
    InstallChunks(GH::Planet::BuildChunks(*State->HomeTerrain, Dirty));
    if (State->HasAuthority()) State->RefreshFootings(HomeCenter, Dirty);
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
            Surface = NewObject<UDynamicMeshComponent>(this);
            Surface->ComponentTags.Add(TEXT("HomeSurface"));
            // 两端独立生成的地表不是可复制的移动平台。角色移动使用世界坐标。
            Surface->SetMobility(EComponentMobility::Static);
            Surface->SetCollisionObjectType(ECC_WorldStatic);
            Surface->SetWorldLocation(HomeCenter);
            Surface->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
            Surface->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Surface->SetCollisionResponseToAllChannels(ECR_Block);
            Surface->bUseAsyncCooking = false;
            Surface->SetComplexAsSimpleCollisionEnabled(true, false);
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
        for (const auto& Chunk : Built)
        {
            constexpr double Size = GH::Planet::FHomeTerrain::ChunkSize * 100;
            const FVector Min = HomeCenter + FVector(Chunk.Key) * Size;
            if (Body->Bounds.GetBox().ExpandBy(10).Intersect(FBox(Min, Min + FVector(Size))))
            {
                Body->WakeAllRigidBodies();
                break;
            }
        }
    }
    const auto& Fallen = State->HomeTerrain->Rocks();
    while (Rocks.Num() < Fallen.Num())
    {
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags |= RF_Transient;
        auto* Actor = GetWorld()->SpawnActor<AGHFallenRock>(Spawn);
        if (!Actor) break;
        Actor->Start(Fallen[Rocks.Num()]);
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven fallen rock cells=%d"), Fallen[Rocks.Num()]->Cells.Num());
        Rocks.Add(Actor);
    }
}

AGHBuildingDebris* AGHHomeScene::FindDebris(int32 GroupId) const
{
    return Debris.FindRef(GroupId).Get();
}

bool AGHHomeScene::RestoreDebris()
{
    // 记录按 ID 递增追加，首项就是组根。沿用脱落时的成员相对变换，只恢复一次整组运动。
    auto& Parts = State->HomePieces;
    TMap<int32, TArray<int32>> Groups;
    for (int32 I = 0; I < Parts.Num(); ++I)
        if (Parts[I].GroupId && !Parts[I].bRemoved) Groups.FindOrAdd(Parts[I].GroupId).Add(I);

    TArray<AGHBuildingDebris*> Created;
    for (const auto& Pair : Groups)
    {
        const auto& Root = Parts[Pair.Value[0]];
        if (Root.Id != Pair.Key || !Root.Motion) break;
        auto* Group = GetWorld()->SpawnActor<AGHBuildingDebris>();
        if (!Group) break;
        Group->Prepare(Parts, Pair.Value);
        Group->SetActorTransform(Root.Motion->Pose, false, nullptr, ETeleportType::TeleportPhysics);
        Group->Reconcile(*this);
        if (!Group->IsActiveGroup())
        {
            Group->Destroy();
            break;
        }
        auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
        Body->SetPhysicsLinearVelocity(Root.Motion->Velocity);
        Body->SetPhysicsAngularVelocityInRadians(Root.Motion->Spin);
        if (Root.Motion->bSleeping) Body->PutAllRigidBodiesToSleep();
        Created.Add(Group);
    }
    if (Created.Num() != Groups.Num())
    {
        for (auto* Group : Created) Group->Destroy();
        return false;
    }
    for (const auto& Pair : Groups) Parts[Pair.Value[0]].Motion.Reset();
    return true;
}

void AGHHomeScene::RemoveBuilding(UGHBuildingBox& Box)
{
    const auto Attached = Box.GetAttachChildren();
    for (USceneComponent* Child : Attached) Child->DestroyComponent();
    Box.DestroyComponent();
}

// 仅在同一静态片改形时使用。先保留完整分块的盒与可见面，剩余的由 SyncBuildings 补建。
void AGHHomeScene::RefreshBlock(const GH::Building::FPiece& Old, GH::Building::FPiece& Next)
{
    namespace B = GH::Building::Block;
    auto* Root = Old.Body.Get();
    Next.Body.Reset();
    if (!Root) return;
    TSet<int32> Collision;
    const auto Visuals = B::DirtyChunks(Old.Cells,Next.Cells,&Collision);
    const auto Changed = [&](const UGHBuildingBox& Box)
    {
        // 取盒中心定位块。合并盒不会跨块，中心不会落在块界上。
        const FVector C = Next.Floor.InverseTransformPosition(Box.GetComponentLocation());
        const FIntVector P(FMath::FloorToInt(C.Y/B::Size), FMath::FloorToInt(C.Z/B::Size),
            FMath::FloorToInt(-C.X/B::Size));
        return Collision.Contains(B::Chunk(P));
    };
    const auto Attachments = Root->GetAttachChildren();
    UGHBuildingBox* Keep = Changed(*Root) ? nullptr : Root;
    for (USceneComponent* Child : Attachments)
    {
        if (auto* Box = Cast<UGHBuildingBox>(Child))
        {
            if (Changed(*Box)) Box->DestroyComponent();
            else if (!Keep) Keep = Box;
        }
        else
        {
            for (int32 I : Visuals)
                if (Child->ComponentHasTag(B::VisualTag(I)))
                {
                    Child->DestroyComponent();
                    break;
                }
        }
    }
    if (!Keep)
    {
        RemoveBuilding(*Root);
        return;
    }
    if (Keep != Root)
    {
        Keep->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
        const auto Retained = Root->GetAttachChildren();
        for (USceneComponent* Child : Retained)
            Child->AttachToComponent(Keep,FAttachmentTransformRules::KeepWorldTransform);
        Root->DestroyComponent();
    }
    Next.Body = Keep;
    ChangedBoxes.Add(Next.Id,MoveTemp(Collision));
}

UGHBuildingBox* AGHHomeScene::MakeStaticBox(const FTransform& Pose, const GH::Building::Wall::FBoxPart& Shape,
    UGHBuildingBox* Parent, bool bEnabled)
{
    auto* Box = NewObject<UGHBuildingBox>(this);
    Box->SetMobility(EComponentMobility::Static);
    if (Parent) Box->SetupAttachment(Parent);
    Box->SetWorldTransform(FTransform(Pose.GetRotation(), Pose.TransformPosition(Shape.Center)));
    Box->InitBoxExtent(Shape.Extent);
    Box->SetCollisionObjectType(ECC_WorldDynamic);
    Box->SetCollisionResponseToAllChannels(ECR_Block);
    Box->SetCollisionEnabled(bEnabled ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
    Box->SetGenerateOverlapEvents(false);
    Box->RegisterComponent();
    return Box;
}

bool AGHHomeScene::CommitConstruction(TArray<GH::Building::FPiece>& Added, TFunctionRef<bool()> Charge,
    TConstArrayView<int32> Retired, TConstArrayView<GH::Building::FPiece> Regrouped)
{
    if (!State.IsValid() || !State->HasAuthority() || !IsReady() ||
        (Added.IsEmpty() && Retired.IsEmpty() && Regrouped.IsEmpty())) return false;
    int32 Previous = INDEX_NONE;
    for (int32 Index : Retired)
    {
        if (Index <= Previous || !State->HomePieces.IsValidIndex(Index) || !State->HomePieces[Index].Fixed())
            return false;
        Previous = Index;
    }
    TArray<int32> Indices;
    if (!Regrouped.IsEmpty())
    {
        TMap<int32,int32> Fixed;
        for (int32 I = 0; I < State->HomePieces.Num(); ++I)
            if (State->HomePieces[I].Fixed()) Fixed.Add(State->HomePieces[I].Id,I);
        for (int32 Index : Retired) Fixed.Remove(State->HomePieces[Index].Id);
        for (const auto& P : Regrouped)
        {
            int32 Index;
            if (!Fixed.RemoveAndCopyValue(P.Id,Index)) return false;
            Indices.Add(Index);
        }
    }
    // 注册阶段关闭碰撞和回调，尚不占用世界编号。付款前任何失败都只需释放临时组件。
    TArray<UGHBuildingBox*> Boxes;
    TArray<int32> Ends;
    const auto Abort = [&]()
    {
        for (int32 I = Boxes.Num()-1; I >= 0; --I) Boxes[I]->DestroyComponent();
        return false;
    };
    for (const auto& Part : Added)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (Ends.Num() == FailBlueprintPart) return Abort();
#endif
        if (!Part.Fixed() || Part.Body.IsValid()) return Abort();
        UGHBuildingBox* Root = nullptr;
        const FTransform Pose = Part.Pose();
        for (const auto& Shape : Part.CollisionBoxes())
        {
            auto* Box = MakeStaticBox(Pose, Shape, Root, false);
            Boxes.Add(Box);
            if (!Box->IsRegistered()) return Abort();
            if (!Root) Root = Box;
        }
        if (!Root) return Abort();
        Ends.Add(Boxes.Num());
    }
    if (!Charge()) return Abort();

    for (int32 I = 0; I < Regrouped.Num(); ++I)
        State->HomePieces[Indices[I]].AssemblyPath = Regrouped[I].AssemblyPath;
    for (int32 Index : Retired)
    {
        auto& Old = State->HomePieces[Index];
        Old.bRemoved = true;
        if (auto* Body = Old.Body.Get()) RemoveBuilding(*Body);
        Old.Body.Reset();
        Indices.Add(Index);
    }
    int32 NextBox = 0;
    for (int32 I = 0; I < Added.Num(); ++I)
    {
        const int32 Index = State->HomePieces.Add(MoveTemp(Added[I]));
        Indices.Add(Index);
        for (; NextBox < Ends[I]; ++NextBox)
        {
            Boxes[NextBox]->Bind(Index);
            Boxes[NextBox]->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        }
    }
    // 发布时要按本次梁柱接管后的实体复查挂点。已准备的组件也只通知一次。
    SyncBuildings(State->HomePieces.Num() - Added.Num());
    State->PublishPieces(Indices);
    return true;
}

void AGHHomeScene::SyncBuildings(int32 FirstStaged)
{
    TArray<int32> Dirty;
    GH::Building::Wall::RefreshCovers(State->HomePieces, &Dirty);
    for (int32 Index : Dirty)
    {
        auto& WallPart = State->HomePieces[Index];
        if (auto* Root = WallPart.Body.Get()) RemoveBuilding(*Root);
        WallPart.Body.Reset();
    }
    const auto& Parts = State->GetHomePieces();
    for (int32 I = 0; I < Parts.Num(); ++I)
    {
        const auto& Part = Parts[I];
        const auto* Mask = ChangedBoxes.Find(Part.Id);
        if (auto* Existing = Part.Body.Get())
        {
            if (!Part.Fixed()) RemoveBuilding(*Existing);
            else if (Existing->PieceIndex != I)
            {
                Existing->PieceIndex = I;
                for (USceneComponent* Child : Existing->GetAttachChildren())
                    if (auto* Box = Cast<UGHBuildingBox>(Child)) Box->PieceIndex = I;
            }
            if (!Mask)
            {
                if (I >= FirstStaged && Part.Fixed()) OnBuildingAdded.Broadcast(*Existing, Part);
                continue;
            }
        }
        if (!Part.Fixed()) continue;
        // 同片的盒共用构件下标。第一只盒负责挂接整片模型及其余碰撞。
        const FTransform Pose = Part.Pose();
        const auto Shapes = Mask ? GH::Building::Block::Boxes(Part.Cells,Mask) : Part.CollisionBoxes();
        for (const auto& Shape : Shapes)
        {
            MakeStaticBox(Pose, Shape, Part.Body.Get(), true)->Bind(I);
        }
        OnBuildingAdded.Broadcast(*Part.Body.Get(), Part);
    }
    ChangedBoxes.Reset();
    SyncDebris();
    for (auto* Pawn : TActorRange<AGHPlanetCharacter>(GetWorld()))
        Pawn->GetCharacterMovement()->bForceNextFloorCheck = true;
}

void AGHHomeScene::SyncDebris()
{
    for (auto* Group : TActorRange<AGHBuildingDebris>(GetWorld())) Group->Reconcile(*this);
}
