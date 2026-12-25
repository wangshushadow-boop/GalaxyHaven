#include "Building/GHHomeBuilding.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBlueprintLoadCheck.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "Debug/GHDebug.h"
#include "TimerManager.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Journey/GHJourney.h"

using namespace GH::Building;

EPlacement GH::Building::CheckDismantle(UWorld& World, const FPiece& Target)
{
    if (!Target.GroupId && Target.Kind == EPart::Foundation && AGHFieldStation::InUse(World, Target.Id))
        return EPlacement::MillInUse;
    return EPlacement::Ready;
}

bool AGHGalaxyGameState::Dismantle(const FPiece& Target)
{
    auto* Scene = GetHomeScene();
    if (!HasAuthority() || !Scene || !Scene->IsReady()) return false;
    if (Target.GroupId)
    {
        auto* Group = Scene->FindDebris(Target.GroupId);
        if (!Group || !Group->IsActiveGroup()) return false;
        TArray<int32> Changed;
        for (int32 I = 0; I < HomePieces.Num(); ++I)
            if (HomePieces[I].GroupId == Target.GroupId) Changed.Add(I);
        if (Changed.Num() != Group->GetMembers().Num() || !Group->Destroy()) return false;
        for (int32 I : Changed)
        {
            HomePieces[I].GroupId = 0;
            HomePieces[I].bRemoved = true;
            if (HomePieces[I].Kind == EPart::Block) HomePieces[I].Cells.Empty();
        }
        PublishPieces(Changed);
        Scene->SyncBuildings();
        return true;
    }

    if (!Target.Body.IsValid()) return false;
    if (CheckDismantle(*GetWorld(), Target) != EPlacement::Ready) return false;
    const int32 Index = Target.Body->PieceIndex;
    if (!HomePieces.IsValidIndex(Index) || !HomePieces[Index].Fixed() || HomePieces[Index].Id != Target.Id)
        return false;
    auto Pending = HomePieces;
    Pending[Index].bRemoved = true;
    return ResolveSupports(Pending, {Index});
}

bool AGHGalaxyGameState::BreakJoint(int32 UpperId, int32 LowerId)
{
    if (!HasAuthority() || UpperId <= 0 || LowerId <= 0 || UpperId == LowerId) return false;
    const int32 Index = HomePieces.IndexOfByPredicate([&](const FPiece& P) { return P.Fixed() && P.Id == UpperId; });
    const auto* Lower = HomePieces.FindByPredicate([&](const FPiece& P) { return P.Fixed() && P.Id == LowerId; });
    if (Index == INDEX_NONE || !Lower || !Lower->Supports(HomePieces[Index])) return false;
    auto Pending = HomePieces;
    Pending[Index].BrokenSupports.Add(LowerId);
    return ResolveSupports(Pending, {Index});
}

bool AGHGalaxyGameState::ResolveSupports(TArray<FPiece>& Pending, TArray<int32> Changed,
    TConstArrayView<FImpact> Impacts, const FVector* BlastCenter, TFunctionRef<bool()> CommitCost,
    TConstArrayView<int32> LocalToWorld)
{
    auto* Scene = GetHomeScene();
    if (!HasAuthority() || !Scene || !Scene->IsReady() || Changed.IsEmpty() || BuildRevision == MAX_int32)
        return false;
    // 断边会把原本连通的多根结构分成两侧。先合并编辑前后的影响域，再以新结构分别复核。
    TSet<int32> Roots;
    for (int32 Index : Changed) Roots.Add(Pending[Index].FloorId);
    Load::ExpandFloors(Roots, HomePieces, Pending);
    auto Floors = Roots.Array();
    Floors.Sort();

    // 积木只暂存所属地基。跨根时补入影响域中的其他静态件，提交仍映射到原世界下标。
    TArray<int32> ExpandedIndices;
    if (!LocalToWorld.IsEmpty() && Floors.Num() > 1)
    {
        const int32 SourceFloorId = Pending[Changed[0]].FloorId;
        ExpandedIndices.Append(LocalToWorld.GetData(), LocalToWorld.Num());
        for (int32 I = 0; I < HomePieces.Num(); ++I)
        {
            const auto& Part = HomePieces[I];
            if (Part.Fixed() && Part.FloorId != SourceFloorId && Roots.Contains(Part.FloorId))
            {
                ExpandedIndices.Add(I);
                Pending.Add(Part);
            }
        }
        LocalToWorld = ExpandedIndices;
    }

    // 暂存新组，全部创建成功后再移交碰撞。主动删除项不参与分组。
    TArray<AGHBuildingDebris*> Spawned;
    const auto Rules = LoadRules(*GetWorld());
    TSet<int32> Visited;
    TArray<TArray<int32>> Groups;
    for (int32 FloorId : Floors)
    {
        if (Visited.Contains(FloorId)) continue;
        TSet<int32> Domain{FloorId};
        Load::ExpandFloors(Domain, Pending);
        Visited.Append(Domain);
        Groups.Append(DetachedGroups(Pending, FloorId, {}, Rules));
    }
    for (const auto& Group : Groups)
    {
        TArray<int32> Indices;
        for (int32 Id : Group)
        {
            const int32 Index = Pending.IndexOfByPredicate([Id](const FPiece& Part) { return Part.Id == Id; });
            check(Index != INDEX_NONE && Pending[Index].Fixed());
            Pending[Index].GroupId = Group[0];
            Indices.Add(Index);
            Changed.AddUnique(Index);
        }
        AGHBuildingDebris* Actor = nullptr;
#if WITH_DEV_AUTOMATION_TESTS
        if (!bFailDebrisSpawn)
#endif
            Actor = GetWorld()->SpawnActor<AGHBuildingDebris>();
        if (!Actor)
        {
            for (auto* Created : Spawned) Created->Destroy();
            return false;
        }
        Actor->Prepare(Pending, Indices);
        Spawned.Add(Actor);
    }
    // 旧形状只在所有残件都成功创建后撤下。新片按 ID 追加，历史编号不复用。
    // 只有残件已全部就绪才允许扣料，拒绝不发布预演状态。
    CheckBlueprintCollapse(*GetWorld(), HomePieces, Pending, Floors);
    if (!CommitCost())
    {
        for (auto* Created : Spawned) Created->Destroy();
        return false;
    }
    Changed.Sort();
    // 先按本地下标顺序提交已有件和新片，最后对外只发布世界下标。
    for (int32& Index : Changed)
    {
        auto& Next = Pending[Index];
        if (!LocalToWorld.IsEmpty()) Index = LocalToWorld[Index];
        const int32 I = Index;
        if (I == HomePieces.Num()) HomePieces.AddDefaulted();
        if (auto* Box = HomePieces[I].Body.Get(); Box &&
            (HomePieces[I].Cells != Next.Cells || HomePieces[I].Drill != Next.Drill))
        {
            if (Next.Fixed() && Next.Kind == EPart::Block) Scene->RefreshBlock(HomePieces[I], Next);
            else
            {
                Scene->RemoveBuilding(*Box);
                Next.Body.Reset();
            }
        }
        HomePieces[I] = MoveTemp(Next);
    }
    if (!ExpandedIndices.IsEmpty()) Changed.Sort();
    // 部分地基失稳或被拆除也会移交积木。只保留仍在同一地基的静态受损格。
    for (int32 FloorId : Floors)
    {
        auto* Damage = BlockDamage.Find(FloorId);
        if (!Damage) continue;
        TSet<int64> Static;
        for (const auto& Part : HomePieces)
            if (Part.Fixed() && Part.Kind == EPart::Block && Part.FloorId == FloorId)
                for (int32 I = 0; I < Part.Cells.Num(); I += Block::Stride)
                    Static.Add(Block::KeyAt(Part.Cells,I));
        for (auto It = Damage->CreateIterator(); It; ++It)
            if (!Static.Contains(It.Key())) It.RemoveCurrent();
        if (Damage->IsEmpty()) BlockDamage.Remove(FloorId);
    }
    Scene->SyncBuildings();
    PublishPieces(Changed);
    // 新组只施加一次冲量。爆破沿爆心到质心的方向，撞击汇总本组成员收到的冲量。
    if (BlastCenter || !Impacts.IsEmpty())
    for (auto* Group : Spawned)
    {
        auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
        const double Mass = Body->GetMass();
        FVector Total = FVector::ZeroVector;
        if (BlastCenter)
            Total = (Body->GetCenterOfMass() - *BlastCenter).GetSafeNormal() * (Mass * FMath::Max(0., BlastSpeed));
        for (const auto& Hit : Impacts)
            if (HomePieces[Hit.Index].GroupId == Group->GetGroupId()) Total += Hit.Impulse;
        if (MaxImpulseSpeed <= 0 || !FMath::IsFinite(MaxImpulseSpeed) || Total.ContainsNaN()) continue;
        const FVector Applied = Total.GetClampedToMaxSize(Mass * MaxImpulseSpeed);
        Body->AddImpulse(Applied);
#if WITH_DEV_AUTOMATION_TESTS
        if (FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven release group=%d impulse=%.1f applied=%.1f limit=%.1f"),
                Group->GetGroupId(), Total.Size(), Applied.Size(), Mass * MaxImpulseSpeed);
#endif
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven support rev=%d floors=%d changes=%d groups=%d"),
        BuildRevision, Floors.Num(), Changed.Num(), Spawned.Num());
    return true;
}

void AGHGalaxyGameState::RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty)
{
    if (!HasAuthority() || !HomeTerrain || (Dirty.IsEmpty() && PendingFootings.IsEmpty())) return;
    // 只保留待复核的根编号，不重放旧构件或旧地形快照。
    auto Retry = MoveTemp(PendingFootings);
    GetWorldTimerManager().ClearTimer(FootingRetryTimer);
    const auto Touched = [&](const FBox& Bounds)
    {
        constexpr double Size = GH::Planet::FHomeTerrain::ChunkSize * 100;
        for (const auto& Key : Dirty)
        {
            const FVector Min = Center + FVector(Key)*Size;
            if (Bounds.Intersect(FBox(Min, Min + FVector(Size)))) return true;
        }
        return false;
    };
    for (const auto& Pair : GetHomeScene()->Debris)
    {
        if (auto* Group = Pair.Value.Get())
        {
            auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
            if (const auto* Instance = Body->GetBodyInstance(); Instance && Touched(Instance->GetBodyBounds().ExpandBy(10)))
                Body->WakeAllRigidBodies();
        }
    }
    TArray<int32> Changed;
    TArray<FPiece> Pending;
    for (const auto& Part : HomePieces)
    {
        if (!Part.Fixed() || !Part.Body.IsValid() || (!IsRoot(Part.Kind) && !Part.GroundModule())) continue;
        // 主碰撞盒在切削后只覆盖一块余料。地形变更仍应检查整个基座的支点。
        const FBox Bounds = Part.Drill.Edited() || Part.GroundModule()
            ? FBox::BuildAABB(FVector::ZeroVector,Part.Extent()).TransformBy(Part.Pose())
            : Part.Body->Bounds.GetBox();
        if (!Retry.Contains(Part.Id) && !Touched(Bounds.ExpandBy(Part.GroundModule() ? 35 : 15))) continue;

        // 地形已完成碰撞更新。支点只接受静态岩土，落石和已倒下的构件不能成为永久锚点。
        const FVector Up = Part.Floor.GetUnitAxis(EAxis::Z);
        uint16 Contacts = 0;
        if (Part.GroundModule())
        {
            bool bBuried;
            Contacts = Module::GroundContacts(*GetWorld(),Part,bBuried);
        }
        else
        {
            for (int32 I = 0; I < 9; ++I)
            {
                if (!Part.HasFooting(I)) continue;
                const FVector P = Part.Floor.TransformPosition(Part.Footing(I));
                FHitResult Hit;
                if (GetWorld()->LineTraceSingleByObjectType(Hit, P + Up * 10, P - Up * (Part.FoundationDepth + 5),
                    FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(HomeSupport),true)) &&
                    Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) Contacts |= 1 << I;
            }
        }
        if (Part.Contacts == Contacts) continue;
        if (Pending.IsEmpty()) Pending = HomePieces;
        const int32 Index = Part.Body->PieceIndex;
        Pending[Index].Contacts = Contacts;
        Changed.Add(Index);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing id=%d contacts=%03x -> %03x chunks=%d"),
            Part.Id, Part.Contacts, Contacts, Dirty.Num());
    }
    if (Changed.IsEmpty()) return;
#if WITH_DEV_AUTOMATION_TESTS
    const bool bInject = !bInjectedFootingFailure && FParse::Param(FCommandLine::Get(), TEXT("GHFailFootingOnce"));
    bInjectedFootingFailure |= bInject;
    TGuardValue<bool> Guard(bFailDebrisSpawn, bFailDebrisSpawn || bInject);
#endif
    if (ResolveSupports(Pending, Changed))
    {
        if (!Retry.IsEmpty())
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing recovered rev=%d"), BuildRevision);
        return;
    }
    for (const int32 Index : Changed) PendingFootings.Add(HomePieces[Index].Id);
    if (Retry.IsEmpty())
        UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven footing retry roots=%d rev=%d"), PendingFootings.Num(), BuildRevision);
    GetWorldTimerManager().SetTimer(FootingRetryTimer, this, &ThisClass::RetryFootings,
        float(GH::Debug::Read(GetWorld(), EGHParam::FootingRetry)), false);
}

void AGHGalaxyGameState::RetryFootings()
{
    if (!GetHomeScene() || !GetHomeScene()->IsReady())
    {
        GetWorldTimerManager().SetTimer(FootingRetryTimer, this, &ThisClass::RetryFootings,
            float(GH::Debug::Read(GetWorld(), EGHParam::FootingRetry)), false);
        return;
    }
    RefreshFootings(GH::Planet::HomeCenter, {});
}

void UGHBuildingBox::Bind(int32 Index)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomePieces.IsValidIndex(Index)) return;
    auto& Piece = State->HomePieces[Index];
    if (!Piece.Fixed() || (Piece.Body.IsValid() && GetAttachParent() != Piece.Body.Get())) return;
    PieceIndex = Index;
    if (!Piece.Body.IsValid()) Piece.Body = this;
    if (!State->HasAuthority()) return;
    OnComponentHit.AddDynamic(this, &UGHBuildingBox::Impact);
    SetNotifyRigidBodyCollision(true);
}

void UGHBuildingBox::Impact(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent* Other,
    FVector Impulse, const FHitResult& Hit)
{
    // 只接受权威物理场景产生的真实刚体接触。回调中不改碰撞或结构。
    auto* Scene = Cast<AGHHomeScene>(GetOwner());
    if (!Scene || !Scene->IsReady() || !Scene->State.IsValid() || !Scene->State->HasAuthority() ||
        !Other || Other->GetCollisionObjectType() != ECC_PhysicsBody || !Other->IsSimulatingPhysics() ||
        Hit.ImpactPoint.ContainsNaN()) return;
    auto* Group = Cast<AGHBuildingDebris>(OtherActor);
    if (Group && !Group->IsActiveGroup()) return;
    const auto& State = *Scene->State;
    if (!State.HomePieces.IsValidIndex(PieceIndex)) return;
    const auto& Target = State.HomePieces[PieceIndex];
    if (!Target.Owns(this)) return;
    const double Speed = (IsRoot(Target.Kind) || Target.GroundModule()) ? State.FoundationImpactSpeed :
        Group ? State.ImpactSpeed : State.RockImpactSpeed;
    const bool bQueued = Scene->Impacts.Enqueue(Target, PieceIndex, Impulse, Speed);
    if (bQueued) Scene->SetActorTickEnabled(true);
#if WITH_DEV_AUTOMATION_TESTS
    if (Group && FMath::IsFinite(Impulse.SizeSquared()) && Impulse.SizeSquared() > 1000000. &&
        FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
    {
        const double Magnitude = Impulse.Size();
        const double Threshold = Speed * Target.MassKg();
        const int32 Revision = State.GetBuildRevision();
        auto& Traces = Group->ImpactTraces;
        auto* Trace = Traces.FindByPredicate([&](const auto& T) { return T.TargetId == Target.Id; });
        if (!Trace) Trace = &Traces.AddDefaulted_GetRef();
        if (Trace->Revision != Revision || Magnitude > Trace->Impulse)
        {
            Trace->TargetId = Target.Id;
            Trace->Revision = Revision;
            Trace->Impulse = Magnitude;
            Trace->Threshold = Threshold;
            Trace->bQueued = bQueued;
            Group->ForceNetUpdate();
        }
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven impact source=%d target=%d impulse=%.1f threshold=%.1f queued=%d rev=%d"),
            Group->GetGroupId(), Target.Id, Magnitude, Threshold, bQueued, Revision);
    }
#endif
}
