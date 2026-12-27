#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeTerrain.h"
#include "Components/DynamicMeshComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Engine/World.h"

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
    DOREPLIFETIME_CONDITION(AGHFallenRock, Cells, COND_InitialOnly);
}

void AGHFallenRock::Start(TSharedRef<const GH::Planet::FFallenRock> Source)
{
    Rock = Source;
    Cells = Rock->Cells;
    SetActorTransform(Rock->Pose.Get(FTransform(GH::Planet::HomeCenter + FVector(Rock->Origin) * 100)));
    BuildShape();
}

void AGHFallenRock::OnRep_Cells()
{
    if (Cells.IsEmpty()) return;
    auto Data = MakeShared<GH::Planet::FFallenRock>();
    Data->Cells = Cells;
    Data->Origin = Cells[0];
    for (const auto& P : Cells) Data->Origin = Data->Origin.ComponentMin(P);
    Rock = Data;
    BuildShape();
}

void AGHFallenRock::TransferMotion(TConstArrayView<TSharedRef<GH::Planet::FFallenRock>> Parts)
{
    // 新刚体从各自原点继承速度，保留原岩块旋转造成的切向分量。
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    const FTransform Pose = GetActorTransform();
    const FVector AngularVelocity = Body->GetPhysicsAngularVelocityInRadians();
    for (const auto& Part : Parts)
    {
        const FVector Origin = Pose.TransformPosition(FVector(Part->Origin - Rock->Origin) * 100.);
        Part->Pose = FTransform(Pose.GetRotation(),Origin);
        Part->Velocity = Body->GetPhysicsLinearVelocityAtPoint(Origin);
        Part->AngularVelocity = AngularVelocity;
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
    if (auto* Scene = State ? State->Home().Scene() : nullptr)
        Scene->OnSurfaceBuilt.Broadcast(Shape, Mesh, Rock->Origin);
    Shape.SetMesh(MoveTemp(Mesh));
    Shape.SetSimpleCollisionShapes(Collision, true);
    Shape.SetMassOverrideInKg(NAME_None, Rock->Cells.Num() * GH::Planet::FFallenRock::DensityKgM3);
    Shape.SetSimulatePhysics(true);
    Shape.SetUseCCD(true);
    if (!HasAuthority()) return;
    Shape.SetPhysicsLinearVelocity(Rock->Velocity);
    Shape.SetPhysicsAngularVelocityInRadians(Rock->AngularVelocity);
    Shape.WakeAllRigidBodies();
}

void AGHFallenRock::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* Body = Cast<UPrimitiveComponent>(GetRootComponent());
    if (!Body || !Body->IsAnyRigidBodyAwake()) return;
    const FVector Down = (GH::Planet::HomeCenter - Body->GetCenterOfMass()).GetSafeNormal();
    Body->AddForce(Down * FMath::Abs(GetWorld()->GetGravityZ()), NAME_None, true);
}

void AGHFallenRock::EndPlay(const EEndPlayReason::Type Reason)
{
    if (const auto* Body = Cast<UPrimitiveComponent>(GetRootComponent()); Body && Rock)
    {
        Rock->Pose = Body->GetComponentTransform();
        Rock->Velocity = Body->GetPhysicsLinearVelocity();
        Rock->AngularVelocity = Body->GetPhysicsAngularVelocityInRadians();
    }
    Super::EndPlay(Reason);
}
