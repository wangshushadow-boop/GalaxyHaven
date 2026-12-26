#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHModuleGround.h"
#include "Algo/Unique.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHSupportIndex.h"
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
    if (!Target.GroupId &&
        AGHFieldStation::InUse(World, Target.Id))
        return EPlacement::MillInUse;
    return EPlacement::Ready;
}

bool AGHGalaxyGameState::Dismantle(const FPiece& Target, TFunctionRef<bool()> CommitCost)
{
    auto* Scene = GetHomeScene();
    if (!HasAuthority() || !Scene || !Scene->IsReady()) return false;
    if (Target.GroupId)
    {
        auto* Group = Scene->FindDebris(Target.GroupId);
        if (!Group || !Group->IsActiveGroup()) return false;
        const auto Changed = Scene->DebrisIndices.FindRef(Target.GroupId);
        if (Changed.Num() != Group->GetMembers().Num() || !CommitCost()) return false;
        Group->Destroy();
        for (int32 I : Changed)
        {
            HomePieces[I].GroupId = 0;
            HomePieces[I].bRemoved = true;
        }
        PublishPieces(Changed);
        Scene->SyncBuildings(Changed);
        return true;
    }

    if (!Target.Body.IsValid()) return false;
    if (CheckDismantle(*GetWorld(), Target) != EPlacement::Ready) return false;
    const int32 Index = Target.Body->PieceIndex;
    if (!HomePieces.IsValidIndex(Index) || !HomePieces[Index].Fixed() || HomePieces[Index].Id != Target.Id)
        return false;
    auto Pending = HomePieces;
    Pending[Index].bRemoved = true;
    TArray<int32> Changed;
    RebuildContacts(Pending,MakeArrayView(&Target.Id,1),Changed);
    Changed.AddUnique(Index);
    return ResolveSupports(Pending,MoveTemp(Changed),{},nullptr,CommitCost);
}

bool AGHGalaxyGameState::BreakJoint(int32 UpperId, int32 LowerId, int32 JointIndex)
{
    if (!HasAuthority() || UpperId <= 0 || LowerId <= 0 || UpperId == LowerId) return false;
    const int32 Index = HomePieces.IndexOfByPredicate([&](const FPiece& P) { return P.Fixed() && P.Id == UpperId; });
    const auto* Lower = HomePieces.FindByPredicate([&](const FPiece& P) { return P.Fixed() && P.Id == LowerId; });
    if (Index == INDEX_NONE || !Lower || !Lower->Supports(HomePieces[Index])) return false;
    TArray<FGHBrokenFace> Cut;
    if (JointIndex != INDEX_NONE && HomePieces[Index].Kind == EPart::Module)
    {
        int32 Selected = 0;
        if (SelectJoint(HomePieces, HomePieces[Index], JointIndex, Selected, nullptr, &Cut) != EPlacement::Ready ||
            Selected != LowerId || Cut.Num() > FGHBrokenFace::MaxFaces - HomePieces[Index].BrokenFaces.Num())
            return false;
    }
    auto Pending = HomePieces;
    if (Cut.IsEmpty()) Pending[Index].BrokenSupports.Add(LowerId);
    else Pending[Index].BrokenFaces.Append(Cut);
    return ResolveSupports(Pending, {Index});
}

bool AGHGalaxyGameState::ResolveSupports(TArray<FPiece>& Pending, TArray<int32> Changed,
    TConstArrayView<FImpact> Impacts, const FVector* BlastCenter, TFunctionRef<bool()> CommitCost)
{
    auto* Scene = GetHomeScene();
    if (!HasAuthority() || !Scene || !Scene->IsReady() || Changed.IsEmpty() || BuildRevision == MAX_int32)
        return false;
    // 同时覆盖编辑前后的接头。断开的各侧一起求解，没有接头的分量不会互相传力。
    TSet<int32> Roots;
    for (int32 Index : Changed)
    {
        Load::Include(Roots,Pending[Index],HomePieces);
        if (HomePieces.IsValidIndex(Index)) Roots.Add(HomePieces[Index].FloorId);
    }
    auto Members = Load::Members(Roots,HomePieces,GetBuildingGrid());
    Members.Append(Changed);
    Members.Sort();
    Members.SetNum(Algo::Unique(Members),EAllowShrinking::No);
    TArray<TArray<int32>> Groups;
    if (!EvaluateStock(Pending,Members,LoadRules(*GetWorld()),Groups,Changed)) return false;

    // 暂存新组，全部创建成功后再移交碰撞。主动删除项不参与分组。
    TArray<AGHBuildingDebris*> Spawned;
    for (const auto& Group : Groups)
    {
        TArray<int32> Indices;
        for (int32 Id : Group)
        {
            const int32 Index = Algo::BinarySearchBy(Pending,Id,&FPiece::Id);
            check(Index != INDEX_NONE && Pending[Index].Fixed());
            Pending[Index].GroupId = Group[0];
            Indices.Add(Index);
            Changed.Add(Index);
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
    if (!CommitCost())
    {
        for (auto* Created : Spawned) Created->Destroy();
        return false;
    }
    Changed.Sort();
    Changed.SetNum(Algo::Unique(Changed),EAllowShrinking::No);
    for (const int32 I : Changed)
    {
        auto& Next = Pending[I];
        if (I == HomePieces.Num()) HomePieces.AddDefaulted();
        if (auto* Box = HomePieces[I].Body.Get(); Box &&
            (HomePieces[I].Drill != Next.Drill || HomePieces[I].Spec != Next.Spec ||
             !HomePieces[I].Pose().Equals(Next.Pose())))
        {
            Scene->RemoveBuilding(*Box);
            if (Next.Body.Get() == Box) Next.Body.Reset();
        }
        HomePieces[I] = MoveTemp(Next);
    }
    Scene->SyncBuildings(Changed);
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
        BuildRevision, Roots.Num(), Changed.Num(), Spawned.Num());
    return true;
}

void AGHGalaxyGameState::RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty)
{
    if (!HasAuthority() || !HomeTerrain || (Dirty.IsEmpty() && PendingFootings.IsEmpty())) return;
    // 只保留待复核的方材编号，不重放旧构件或旧地形快照。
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
        if (!Part.Fixed() || !Part.Body.IsValid()) continue;
        const FBox Bounds = FBox::BuildAABB(FVector::ZeroVector,Part.Extent()).TransformBy(Part.Pose());
        if (!Retry.Contains(Part.Id) && !Touched(Bounds.ExpandBy(35))) continue;
        const uint16 Contacts = Module::GroundContacts(*GetWorld(),Part);
        if (Part.Contacts == Contacts) continue;
        if (Pending.IsEmpty()) Pending = HomePieces;
        const int32 Index = Part.Body->PieceIndex;
        Pending[Index].Contacts = Contacts;
        Changed.Add(Index);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing id=%d contacts=%d -> %d chunks=%d"),
            Part.Id, Part.Contacts, Contacts, Dirty.Num());
    }
    if (Changed.IsEmpty()) return;
    if (ResolveSupports(Pending, Changed))
    {
        if (!Retry.IsEmpty())
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing recovered rev=%d"), BuildRevision);
        return;
    }
    for (const int32 Index : Changed) PendingFootings.Add(HomePieces[Index].Id);
    if (Retry.IsEmpty())
        UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven footing retry pieces=%d rev=%d"), PendingFootings.Num(), BuildRevision);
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
    const double Speed = Target.Contacts ? State.FoundationImpactSpeed :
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
