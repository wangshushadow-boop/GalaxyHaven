#include "Building/GHHomeBuilding.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "Debug/GHDebug.h"
#include "TimerManager.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"

using namespace GH::Building;

void UGHBuildingState::RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty)
{
    auto* Scene = ActiveScene();
    if (!GetOwner()->HasAuthority() || !Scene || (Dirty.IsEmpty() && PendingFootings.IsEmpty())) return;
    // 只保留待复核的方材编号，不重放旧构件或旧地形快照。
    auto Retry = MoveTemp(PendingFootings);
    GetWorld()->GetTimerManager().ClearTimer(FootingRetryTimer);
    const auto Touched = [&](const FBox& Bounds)
    {
        for (const auto& Key : Dirty)
            if (GH::Planet::FHomeTerrain::IntersectsChunk(Center,Key,Bounds)) return true;
        return false;
    };
    for (const auto& Pair : Scene->Debris)
    {
        if (auto* Group = Pair.Value.Get())
        {
            auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
            if (const auto* Instance = Body->GetBodyInstance(); Instance && Touched(Instance->GetBodyBounds().ExpandBy(10)))
                Body->WakeAllRigidBodies();
        }
    }
    // 跨区块的长杆只复核一次。重试按编号重新取现场，不能依赖本次有脏区块。
    TSet<int32> Candidates;
    for (const int32 Id : Retry)
    {
        const int32 Index = Algo::BinarySearchBy(HomePieces,Id,&FPiece::Id);
        if (Index != INDEX_NONE) Candidates.Add(Index);
    }
    constexpr double MarginCm = 35.;
    for (const auto& Key : Dirty)
    {
        if (Center.ContainsNaN()) break;
        const auto Bounds = GH::Planet::FHomeTerrain::ChunkBounds(Center,Key);
        FBuildingGrid::Visit(Grid(),HomePieces,Bounds.ExpandBy(MarginCm),[&](const FPiece& P)
        {
            if (P.Body.IsValid() && P.WorldBounds().ExpandBy(MarginCm).Intersect(Bounds))
                Candidates.Add(int32(&P-HomePieces.GetData()));
        });
    }
    auto Indices = Candidates.Array();
    Indices.Sort();
    FStructureEdit Edit;
    for (int32 Index : Indices)
    {
        const auto& Part = HomePieces[Index];
        if (!Part.Fixed() || !Part.Body.IsValid()) continue;
        const uint16 Contacts = Module::GroundContacts(*GetWorld(),Part);
        if (Part.Contacts == Contacts) continue;
        Edit.Add(Index,Part).Contacts = Contacts;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing id=%d contacts=%d -> %d chunks=%d"),
            Part.Id, Part.Contacts, Contacts, Dirty.Num());
    }
    if (Edit.Changed.IsEmpty()) return;
    const auto Changed = Edit.Changed;
    if (ResolveSupports(MoveTemp(Edit)))
    {
        if (!Retry.IsEmpty())
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing recovered rev=%d"), BuildRevision);
        return;
    }
    for (const int32 Index : Changed) PendingFootings.Add(HomePieces[Index].Id);
    if (Retry.IsEmpty())
        UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven footing retry pieces=%d rev=%d"), PendingFootings.Num(), BuildRevision);
    GetWorld()->GetTimerManager().SetTimer(FootingRetryTimer, this, &ThisClass::RetryFootings,
        float(GH::Debug::Read(GetWorld(), EGHParam::FootingRetry)), false);
}

void UGHBuildingState::RetryFootings()
{
    const auto* Scene = ActiveScene();
    if (!Scene || !Scene->IsReady())
    {
        GetWorld()->GetTimerManager().SetTimer(FootingRetryTimer, this, &ThisClass::RetryFootings,
            float(GH::Debug::Read(GetWorld(), EGHParam::FootingRetry)), false);
        return;
    }
    RefreshFootings(GH::Planet::HomeCenter, {});
}

void UGHBuildingBox::Bind(int32 Index)
{
    PieceIndex = Index;
    if (!GetOwner()->HasAuthority() || GetNetMode() == NM_Client) return;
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
    const auto& Parts = State.Structures().Pieces();
    if (!Parts.IsValidIndex(PieceIndex)) return;
    const auto& Target = Parts[PieceIndex];
    if (!Target.Owns(this)) return;
    const auto Limit = Target.Contacts ? EGHParam::FoundationImpactSpeed :
        Group ? EGHParam::ImpactSpeed : EGHParam::RockImpactSpeed;
    const double Speed = GH::Debug::Read(GetWorld(), Limit);
    const bool bQueued = Scene->Impacts.Enqueue(Target, PieceIndex, Impulse, Speed);
    if (bQueued) Scene->SetActorTickEnabled(true);
#if WITH_DEV_AUTOMATION_TESTS
    if (Group && FMath::IsFinite(Impulse.SizeSquared()) && Impulse.SizeSquared() > 1000000. &&
        FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
    {
        const double Magnitude = Impulse.Size();
        const double Threshold = Speed * Target.MassKg();
        const int32 Revision = State.Structures().Revision();
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven impact source=%d target=%d impulse=%.1f threshold=%.1f queued=%d rev=%d"),
            Group->GetGroupId(), Target.Id, Magnitude, Threshold, bQueued, Revision);
    }
#endif
}
