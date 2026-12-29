#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeTerrain.h"
#include "Components/DynamicMeshComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHChunkStreaming.h"
#include "Building/GHBuildingSync.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Engine/World.h"
#include "Misc/Crc.h"

AGHFallenRock::AGHFallenRock()
{
    bReplicates = true;
    SetReplicateMovement(true);
    auto* Shape = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("RockShape"));
    SetRootComponent(Shape);
    Shape->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
    Shape->bUseAsyncCooking = false;
    Shape->SetMobility(EComponentMobility::Movable);
    Shape->SetCollisionObjectType(ECC_PhysicsBody);
    Shape->SetCollisionResponseToAllChannels(ECR_Block);
    Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Shape->SetEnableGravity(false);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void AGHFallenRock::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHFallenRock, Release, COND_InitialOnly);
}

void AGHFallenRock::Start(TSharedRef<const GH::Planet::FFallenRock> Source, int32 TerrainRevision)
{
    Rock = Source;
    Release.TerrainRevision = TerrainRevision;
    Release.Cells = Rock->Cells;
    HashRelease();
    const auto Origin = GH::Planet::FrameFor(GetWorld()).ToWorld(FVector(Rock->Origin));
    SetActorTransform(Rock->Pose.Get(FTransform(Origin)));
    BuildShape();
}

void AGHFallenRock::HashRelease()
{
    ShapeHash = FCrc::MemCrc32(Release.Cells.GetData(), Release.Cells.Num() * sizeof(FIntVector), Release.TerrainRevision);
}

bool AGHFallenRock::IsNetRelevantFor(const AActor* RealViewer, const AActor*, const FVector&) const
{
    const auto* Sync = RealViewer ? RealViewer->FindComponentByClass<UGHBuildingSync>() : nullptr;
    return Sync && Sync->WantsRock(ShapeHash);
}

void AGHFallenRock::OnRep_ReplicatedMovement()
{
    if (!Rock) return;
    if (Motion.Held && GetReplicatedMovement().bRepPhysics) return;
    Motion.Held.Reset();
    SyncReplicatedPhysicsSimulation();
    Super::OnRep_ReplicatedMovement();
}

void AGHFallenRock::Reconcile()
{
    if (HasAuthority() || Release.Cells.IsEmpty()) return;
    const auto* Sync = GH::Planet::LocalSync(*GetWorld());
    if (!Sync || !Sync->WantsRock(ShapeHash))
    {
        // 退出订阅到网络通道关闭之间仍可能有多帧，也可能在通道关闭前重新进入。
        if (Rock)
        {
            auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
            Motion.Held.Reset();
            Body->SetSimulatePhysics(false);
            Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            SetActorHiddenInGame(true);
            Rock.Reset();
        }
        return;
    }
    if (Rock) return;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    if (!Scene || !Scene->IsReady() || State->Planet().Revision() < Release.TerrainRevision) return;
    auto Data = MakeShared<GH::Planet::FFallenRock>();
    Data->Cells = Release.Cells;
    Data->Origin = Data->Cells[0];
    for (const auto& P : Data->Cells) Data->Origin = Data->Origin.ComponentMin(P);
    const auto Pose = GH::Planet::PendingPose(*this);
    const auto Bounds = Data->WorldBounds(Pose);
    if (!Sync->Covers(Bounds, GH::Planet::ContactMarginCm) ||
        !Scene->EnsureArea(Bounds, GH::Planet::ContactMarginCm)) return;
    SetActorTransform(Pose, false, nullptr, ETeleportType::TeleportPhysics);
    Rock = Data;
    BuildShape();
    OnRep_ReplicatedMovement();
}

void AGHFallenRock::TransferMotion(TConstArrayView<TSharedRef<GH::Planet::FFallenRock>> Parts)
{
    // 新刚体从各自原点继承速度，保留原岩块旋转造成的切向分量。
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    const FTransform Pose = GetActorTransform();
    const auto Velocity = Motion.Read(*Body);
    for (const auto& Part : Parts)
    {
        const FVector Origin = Pose.TransformPosition(FVector(Part->Origin - Rock->Origin) * 100.);
        Part->Pose = FTransform(Pose.GetRotation(),Origin);
        Part->Velocity = Velocity.At(Origin);
        Part->AngularVelocity = Velocity.Angular;
    }
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AGHFallenRock::BuildShape()
{
    auto& Shape = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
    UE::Geometry::FDynamicMesh3 Mesh;
    FKAggregateGeom Collision;
    GH::Planet::BuildRock(*Rock, Mesh, Collision);
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr)
        Scene->OnSurfaceBuilt.Broadcast(Shape, Mesh, Rock->Origin);
    Shape.SetMesh(MoveTemp(Mesh));
    Shape.SetSimpleCollisionShapes(Collision, true);
    Shape.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    SetActorHiddenInGame(false);
    Shape.SetMassOverrideInKg(NAME_None, Rock->Cells.Num() * GH::Planet::FFallenRock::DensityKgM3);
    Shape.SetSimulatePhysics(true);
    Shape.SetUseCCD(true);
    if (!HasAuthority()) return;
    Shape.SetPhysicsLinearVelocity(Rock->Velocity);
    Shape.SetPhysicsAngularVelocityInRadians(Rock->AngularVelocity);
    if (Rock->bSleeping) Shape.PutAllRigidBodiesToSleep();
    else Shape.WakeAllRigidBodies();
}

void AGHFallenRock::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Rock) return Reconcile();
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    if (!Motion.PrepareStep(*Body, DeltaSeconds)) return;
    const FVector Down = GH::Planet::FrameFor(GetWorld()).GravityAt(Body->GetCenterOfMass());
    Body->AddForce(Down * FMath::Abs(GetWorld()->GetGravityZ()), NAME_None, true);
}

void AGHFallenRock::SaveMotion()
{
    if (auto* Body = Cast<UPrimitiveComponent>(GetRootComponent()); HasAuthority() && Body && Rock)
    {
        Rock->Pose = Body->GetComponentTransform();
        const auto Velocity = Motion.Read(*Body);
        Rock->Velocity = Velocity.Linear;
        Rock->AngularVelocity = Velocity.Angular;
        Rock->bSleeping = !Motion.Held && !Body->IsAnyRigidBodyAwake();
    }
}
