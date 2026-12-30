#include "Building/GHHomeBuilding.h"
#include "Algo/BinarySearch.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "Debug/GHDebug.h"
#include "TimerManager.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"

using namespace GH::Building;

bool UGHBuildingState::PrepareFootings(const TMap<FIntVector, float>& Samples)
{
    const auto& WorldPlanet = CastChecked<AGHGalaxyGameState>(GetOwner())->Planet();
    auto* Scene = WorldPlanet.Scene();
    if (!GetOwner()->HasAuthority() || !Scene || !Scene->IsReady() || !FootingsReady()) return false;
    if (HomePieces.IsEmpty()) return true;
    // 结算前按含断裂的最终格点查全局索引，未驻留的固定件也参与筛选。
    TSet<FIntVector> Points;
    Samples.GetKeys(Points);
    const auto Candidates = Module::AffectedFootings(Grid(), HomePieces, WorldPlanet.Frame(), Points);
    return Module::EnsureFootingAreas(*Scene, HomePieces, Candidates);
}

void UGHBuildingState::RefreshFootings(const TArray<FIntVector>& Dirty, const TSet<FIntVector>& Points)
{
    if (!GetOwner()->HasAuthority() || (Points.IsEmpty() && FootingsReady())) return;
    auto& WorldPlanet = CastChecked<AGHGalaxyGameState>(GetOwner())->Planet();
    const auto& Frame = WorldPlanet.Frame();
    auto* Scene = WorldPlanet.Scene();
    if (!Scene || !Scene->IsReady())
    {
        // 施工已经结算但碰撞安装失败时，把本次地锚留给重开后的现场复核。
        for (int32 Index : Module::AffectedFootings(Grid(), HomePieces, Frame, Points))
            PendingFootings.Add(HomePieces[Index].Id);
        return;
    }
    AdvanceBurns();
    // 只保留待复核的方材编号，不重放旧构件或旧地形快照。
    auto Retry = MoveTemp(PendingFootings);
    GetWorld()->GetTimerManager().ClearTimer(FootingRetryTimer);
    const auto Touched = [&](const FBox& Bounds)
    {
        for (const auto& Key : Dirty)
            if (GH::Planet::FHomeTerrain::IntersectsChunk(Frame, Key, Bounds)) return true;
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
    auto Candidates = Module::AffectedFootings(Grid(), HomePieces, Frame, Points);
    for (const int32 Id : Retry)
    {
        const int32 Index = Algo::BinarySearchBy(HomePieces,Id,&FPiece::Id);
        if (Index != INDEX_NONE && HomePieces[Index].Fixed()) Candidates.Add(Index);
    }
    const auto Defer = [&](const auto& Slots)
    {
        for (int32 Index : Slots) PendingFootings.Add(HomePieces[Index].Id);
        if (Retry.IsEmpty())
            UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven footing retry pieces=%d rev=%d"), PendingFootings.Num(), BuildRevision);
        GetWorld()->GetTimerManager().SetTimer(FootingRetryTimer, this, &ThisClass::RetryFootings,
            float(GH::Debug::Read(GetWorld(), EGHParam::FootingRetry)), false);
    };
    // 重开或重试时可能尚未恢复全部地形。整批等齐，避免用部分接触错误触发坍塌。
    if (!Module::EnsureFootingAreas(*Scene, HomePieces, Candidates))
    {
        Defer(Candidates);
        return;
    }
    // 地基已到齐，重新求解后只保留仍待移交的接触区。重试间隔可长于普通操作的临时保留期。
    if (!Retry.IsEmpty() || !PendingReleaseChunks.IsEmpty()) WorldPlanet.MarkChanged();
    PendingReleaseChunks.Reset();
    auto Indices = Candidates.Array();
    Indices.Sort();
    FStructureEdit Edit;
    for (int32 Index : Indices)
    {
        const auto& Part = HomePieces[Index];
        // 接触由构件余料几何和地形决定，无需依赖构件的现场碰撞体。
        const uint16 Contacts = Module::GroundContacts(*GetWorld(),Part);
        if (Part.Contacts == Contacts) continue;
        Edit.Add(Index,Part).Contacts = Contacts;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing id=%d contacts=%d -> %d chunks=%d"),
            Part.Id, Part.Contacts, Contacts, Dirty.Num());
    }
    if (Edit.Changed.IsEmpty()) return;
    const auto Changed = Edit.Changed;
    // 只改地锚，保留断口。支撑求解沿构件连接跨区块传播，全部失稳组一次提交。
    if (ResolveSupports(MoveTemp(Edit), {}, nullptr, [] { return true; }, &PendingReleaseChunks) == EPlacement::Ready)
    {
        if (!Retry.IsEmpty())
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven footing recovered rev=%d"), BuildRevision);
        return;
    }
    Defer(Changed);
}

void UGHBuildingState::RetryFootings()
{
    RefreshFootings({}, {});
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
    // 火致残件仍被固定构件挡住，不能触发撤锚和断边。
    if (Group && (!Group->IsActiveGroup() || Group->FromFire())) return;
    const auto& State = *Scene->State;
    const auto& Parts = State.Planet().Structures().Pieces();
    if (!Parts.IsValidIndex(PieceIndex)) return;
    const auto& Target = Parts[PieceIndex];
    if (!Target.Owns(this)) return;
    const auto Limit = Target.Contacts ? EGHParam::FoundationImpactSpeed :
        Group ? EGHParam::ImpactSpeed : EGHParam::RockImpactSpeed;
    const double Speed = GH::Debug::Read(GetWorld(), Limit);
    const bool bQueued = Scene->Impacts.Enqueue(Target, PieceIndex, Impulse, Speed);
    if (bQueued) Scene->bStepStructures = true;
#if WITH_DEV_AUTOMATION_TESTS
    if (Group && FMath::IsFinite(Impulse.SizeSquared()) && Impulse.SizeSquared() > 1000000. &&
        FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
    {
        const double Magnitude = Impulse.Size();
        const double Threshold = Speed * Target.MassKg();
        const int32 Revision = State.Planet().Structures().Revision();
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven impact source=%d target=%d impulse=%.1f threshold=%.1f queued=%d rev=%d"),
            Group->GetGroupId(), Target.Id, Magnitude, Threshold, bQueued, Revision);
    }
#endif
}
