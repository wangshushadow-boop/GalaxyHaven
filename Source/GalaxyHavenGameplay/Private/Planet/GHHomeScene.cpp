#include "Planet/GHHomeScene.h"
#include "Algo/Unique.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildValidation.h"
#include "PhysicsEngine/BodySetup.h"
#include "Building/GHPartShape.h"
#include "Building/GHBuildingDebris.h"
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
    TArray<AGHBuildingDebris*> Created;
    for (const auto& Pair : DebrisIndices)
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
    if (Created.Num() != DebrisIndices.Num())
    {
        for (auto* Group : Created) Group->Destroy();
        return false;
    }
    for (const auto& Pair : DebrisIndices) Parts[Pair.Value[0]].Motion.Reset();
    return true;
}

void AGHHomeScene::RemoveBuilding(UGHBuildingBox& Box)
{
    const auto Attached = Box.GetAttachChildren();
    for (USceneComponent* Child : Attached) Child->DestroyComponent();
    Box.DestroyComponent();
}

UGHBuildingBox* AGHHomeScene::MakeStockBody(const GH::Building::FPiece& Part)
{
    UGHBuildingBox* Root = nullptr;
    const auto Pose = Part.Pose();
    for (const auto& Shape : Part.CollisionBoxes())
    {
        auto* Box = NewObject<UGHBuildingBox>(this);
        Box->SetMobility(EComponentMobility::Static);
        if (Root) Box->SetupAttachment(Root);
        else Root = Box;
        Box->SetWorldTransform(FTransform(Pose.GetRotation(),Pose.TransformPosition(Shape.Center)));
        Box->InitBoxExtent(Shape.Extent);
        Box->SetCollisionObjectType(ECC_WorldDynamic);
        // 只在暂存阶段忽略碰撞。整笔提交后仍由实体盒阻挡人物、射线和物理物体。
        Box->SetCollisionResponseToAllChannels(ECR_Ignore);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Box->SetGenerateOverlapEvents(false);
        Box->RegisterComponent();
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

bool AGHHomeScene::CommitConstruction(TArray<GH::Building::FPiece>& Added, TFunctionRef<bool()> Charge,
    TConstArrayView<int32> Retired, TConstArrayView<GH::Building::FPiece> Regrouped,
    TConstArrayView<GH::Building::FPiece> Updates)
{
    if (!State.IsValid() || !State->HasAuthority() || !IsReady() ||
        (Added.IsEmpty() && Retired.IsEmpty() && Regrouped.IsEmpty() && Updates.IsEmpty())) return false;
    int32 Previous = INDEX_NONE;
    for (int32 Index : Retired)
    {
        if (Index <= Previous || !State->HomePieces.IsValidIndex(Index) || !State->HomePieces[Index].Fixed() ||
            GH::Building::CheckDismantle(*GetWorld(),State->HomePieces[Index]) != GH::Building::EPlacement::Ready)
            return false;
        Previous = Index;
    }
    using namespace GH::Building;
    // 在单一副本上同时检查撤下、新装和同 ID 修改。残件准备与扣款在 ResolveSupports 中只提交一次。
    auto Model = State->HomePieces;
    TArray<int32> Indices, ChangedIds, GeometryIndices;
    TMap<int32,int32> Fixed;
    if (Regrouped.Num() || Updates.Num())
        for (int32 I = 0; I < Model.Num(); ++I)
            if (Model[I].Fixed()) Fixed.Add(Model[I].Id,I);
    for (int32 Index : Retired)
    {
        auto& P = Model[Index];
        P.bRemoved = true;
        Fixed.Remove(P.Id);
        Indices.Add(Index);
        ChangedIds.Add(P.Id);
    }
    for (const auto& P : Regrouped)
    {
        int32 Index;
        if (!Fixed.RemoveAndCopyValue(P.Id,Index)) return false;
        Model[Index].AssemblyPath = P.AssemblyPath;
        Indices.Add(Index);
    }
    bool bReanchored = false;
    for (const auto& P : Updates)
    {
        int32 Index;
        if (!Fixed.RemoveAndCopyValue(P.Id,Index) || !P.Fixed() || !Validation::ValidPlacement(P)) return false;
        auto& Old = Model[Index];
        if (P.FloorId != Old.FloorId)
        {
            if (!GH::Building::Blueprint::MayReanchor(Old,P)) return false;
            bReanchored = true;
        }
        else if (!P.Floor.Equals(Old.Floor)) return false;
        if (P.Rotation != Old.Rotation ||
            P.Spec.Shape != Old.Spec.Shape || P.Spec.Material != Old.Spec.Material ||
            P.Spec.StartCm < Old.Spec.StartCm || Module::EndCm(P.Spec)>Module::EndCm(Old.Spec)) return false;
        if (P.Spec != Old.Spec || !P.Pose().Equals(Old.Pose()) || P.Drill != Old.Drill)
        {
            if (CheckDismantle(*GetWorld(),Old) != EPlacement::Ready) return false;
            GeometryIndices.Add(Index);
        }
        const auto Body = Old.Body;
        Old = P;
        Old.Body = Body;
        Indices.Add(Index);
        ChangedIds.Add(P.Id);
    }
    for (int32 I=0; I<Added.Num(); ++I)
    {
        const auto& P = Added[I];
        if (!P.Fixed() || P.Body.IsValid() || !Validation::ValidPlacement(P) ||
            (Model.Num() && P.Id<=Model.Last().Id)) return false;
        GeometryIndices.Add(Model.Num());
        Indices.Add(Model.Add(P));
        ChangedIds.Add(P.Id);
    }
    if (bReanchored)
    {
        TMap<int32,const FPiece*> Roots;
        for (const auto& P : Model)
            if (P.GroundModule()) Roots.Add(P.Id,&P);
        for (const auto& P : Model)
        {
            const auto* Root = Roots.Find(P.FloorId);
            if (!Root || !(*Root)->Floor.Equals(P.Floor)) return false;
        }
    }
    TArray<int32> Linked;
    if (!RebuildContacts(Model,ChangedIds,Linked,!GeometryIndices.IsEmpty())) return false;
    Indices.Append(Linked); // 与断裂、脱落的变更在提交前统一去重。
    // 结构解算后只准备实际留在原位的件。失败时销毁本笔临时碰撞，原碰撞和库存保持不变。
    TArray<UGHBuildingBox*> Staged;
    const auto StageAndCharge = [&]()
    {
        for (const int32 Index : GeometryIndices)
        {
            auto& Part = Model[Index];
            if (!Part.Fixed()) continue;
#if WITH_DEV_AUTOMATION_TESTS
            if (FailBlueprintPart >= 0 && Index-State->HomePieces.Num() == FailBlueprintPart) return false;
#endif
            auto* Box = MakeStockBody(Part);
            if (!Box) return false;
            Staged.Add(Box);
            Part.Body = Box;
        }
        return Charge();
    };
    if (State->ResolveSupports(Model,MoveTemp(Indices),{},nullptr,StageAndCharge)) return true;
    for (auto* Box : Staged) RemoveBuilding(*Box);
    return false;
}

void AGHHomeScene::SyncBuildings(TConstArrayView<int32> Changed)
{
    const auto& Parts = State->GetHomePieces();
    const int32 Count = Changed.IsEmpty() ? Parts.Num() : Changed.Num();
    for (int32 Slot = 0; Slot < Count; ++Slot)
    {
        const int32 I = Changed.IsEmpty() ? Slot : Changed[Slot];
        const auto& Part = Parts[I];
        if (Part.Fixed() && Part.Kind == GH::Building::EPart::Module &&
            (!Part.Body.IsValid() || Part.Body->PieceIndex == INDEX_NONE))
        {
            auto* Root = Part.Body.IsValid() ? Part.Body.Get() : MakeStockBody(Part);
            if (!ensure(Root)) continue;
            State->HomePieces[I].Body.Reset();
            const auto Enable = [I](UGHBuildingBox* Box)
            {
                Box->SetCollisionResponseToAllChannels(ECR_Block);
                Box->Bind(I);
            };
            Enable(Root);
            for (USceneComponent* Child : Root->GetAttachChildren())
                if (auto* Box = Cast<UGHBuildingBox>(Child)) Enable(Box);
            OnBuildingAdded.Broadcast(*Root,Part);
            continue;
        }
        if (auto* Existing = Part.Body.Get())
        {
            if (!Part.Fixed()) RemoveBuilding(*Existing);
            else if (Existing->PieceIndex != I)
            {
                Existing->PieceIndex = I;
                for (USceneComponent* Child : Existing->GetAttachChildren())
                    if (auto* Box = Cast<UGHBuildingBox>(Child)) Box->PieceIndex = I;
            }
        }
    }
    SyncDebris(Changed);
    for (auto* Pawn : TActorRange<AGHPlanetCharacter>(GetWorld()))
        Pawn->GetCharacterMovement()->bForceNextFloorCheck = true;
}

void AGHHomeScene::SyncDebris(TConstArrayView<int32> Changed)
{
    const auto& Parts = State->GetHomePieces();
    const bool bAll = Changed.IsEmpty();
    if (bAll) DebrisIndices.Reset();
    TSet<int32> Groups;
    const int32 Count = bAll ? Parts.Num() : Changed.Num();
    for (int32 Slot = 0; Slot < Count; ++Slot)
    {
        const int32 I = bAll ? Slot : Changed[Slot];
        const auto& Part = Parts[I];
        // 整组被拆走时组号已清零，仍可用原组首件的稳定编号撤下旧索引。
        if (!bAll && DebrisIndices.Contains(Part.Id)) Groups.Add(Part.Id);
        if (Part.GroupId && !Part.bRemoved && !Part.Body.IsValid())
        {
            DebrisIndices.FindOrAdd(Part.GroupId).Add(I);
            if (!bAll) Groups.Add(Part.GroupId);
        }
    }
    if (!bAll && Groups.IsEmpty()) return;
    for (int32 Id : Groups)
    {
        auto& Members = DebrisIndices.FindChecked(Id);
        Members.RemoveAll([&](int32 I) { return Parts[I].GroupId != Id || Parts[I].bRemoved; });
        if (Members.IsEmpty()) DebrisIndices.Remove(Id);
        else
        {
            Members.Sort();
            Members.SetNum(Algo::Unique(Members), EAllowShrinking::No);
        }
    }
    // 刚体和建筑版本可能先后到达，包含尚未激活的组。
    for (auto* Group : TActorRange<AGHBuildingDebris>(GetWorld()))
        if (bAll || Groups.Contains(Group->GetGroupId())) Group->Reconcile(*this);
}
