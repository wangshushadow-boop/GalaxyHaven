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

bool AGHFallenRock::Chip(AGHHomeScene& Scene, GH::Planet::FHomeTerrain& Terrain, FVector Point, double Radius)
{
    using namespace GH::Planet;
    if (!HasAuthority() || !Rock || Radius <= 0. || Point.ContainsNaN()) return false;
    const int32 Index = Scene.Rocks.IndexOfByPredicate([this](const auto& Actor){ return Actor.Get() == this; });
    if (Index == INDEX_NONE || !Terrain.Fallen.IsValidIndex(Index) || &Terrain.Fallen[Index].Get() != Rock.Get() ||
        Scene.Rocks.Num() != Terrain.Fallen.Num()) return false;

    const FTransform Pose = GetActorTransform();
    const FVector Local = Pose.InverseTransformPosition(Point);
    TSet<FIntVector> Left;
    for (const auto& Cell : Rock->Cells)
    {
        const FVector Center = FVector(Cell - Rock->Origin) * 100.;
        if (FBox::BuildAABB(Center,FVector(50.)).ComputeSquaredDistanceToPoint(Local) > Radius * Radius)
            Left.Add(Cell);
    }
    if (Left.Num() == Rock->Cells.Num()) return false;

    // 剩余岩块按六邻域重新分组。沿用初始形状复制协议，重建刚体时保留当前姿态和速度。
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    TArray<TSharedRef<FFallenRock>> Parts;
    TArray<AGHFallenRock*> Spawned;
    for (const auto& Seed : Rock->Cells)
    {
        if (!Left.Remove(Seed)) continue;
        auto Part = MakeShared<FFallenRock>();
        Part->Origin = Seed;
        Part->Cells.Add(Seed);
        for (int32 I = 0; I < Part->Cells.Num(); ++I)
        {
            const FIntVector Cell = Part->Cells[I];
            for (int32 Axis = 0; Axis < 3; ++Axis)
            for (int32 Sign : {-1,1})
            {
                auto Neighbor = Cell;
                Neighbor[Axis] += Sign;
                if (!Left.Remove(Neighbor)) continue;
                Part->Cells.Add(Neighbor);
                Part->Origin = Part->Origin.ComponentMin(Neighbor);
            }
        }
        const FVector Origin = Pose.TransformPosition(FVector(Part->Origin - Rock->Origin) * 100.);
        Part->Pose = FTransform(Pose.GetRotation(),Origin);
        Part->Velocity = Body->GetPhysicsLinearVelocityAtPoint(Origin);
        Part->AngularVelocity = Body->GetPhysicsAngularVelocityInRadians();
        auto* Actor = GetWorld()->SpawnActor<AGHFallenRock>();
        if (!Actor)
        {
            for (auto* Pending : Spawned) Pending->Destroy();
            return false;
        }
        Spawned.Add(Actor);
        Parts.Add(Part);
    }
    // 两份索引同时替换，重新进入家园也不会复活旧碎块。坍塌物不重复结算采矿产出。
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Scene.Rocks.RemoveAt(Index);
    Terrain.Fallen.RemoveAt(Index);
    for (int32 I = 0; I < Parts.Num(); ++I)
    {
        Terrain.Fallen.Add(Parts[I]);
        Scene.Rocks.Add(Spawned[I]);
        Spawned[I]->Start(Parts[I]);
    }
    Destroy();
    return true;
}

void AGHFallenRock::BuildShape()
{
    auto& Shape = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
    UE::Geometry::FDynamicMesh3 Mesh;
    FKAggregateGeom Collision;
    GH::Planet::BuildRock(*Rock, Mesh, Collision);
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->GetHomeScene() : nullptr)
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
