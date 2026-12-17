#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeTerrain.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"

AGHFallenRock::AGHFallenRock()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void AGHFallenRock::Start(UPrimitiveComponent& Shape, TSharedRef<const GH::Planet::FFallenRock> Source, FVector Center)
{
    Rock = Source;
    Origin = Center;
    SetRootComponent(&Shape);
    Shape.SetMobility(EComponentMobility::Movable);
    Shape.SetWorldTransform(Rock->Pose.Get(FTransform(Center + FVector(Rock->Origin) * 100)));
    Shape.SetCollisionObjectType(ECC_PhysicsBody);
    Shape.SetCollisionResponseToAllChannels(ECR_Block);
    Shape.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Shape.SetEnableGravity(false);
    Shape.RegisterComponent();
    Shape.SetMassOverrideInKg(NAME_None, Rock->Cells.Num() * GH::Planet::FFallenRock::DensityKgM3);
    Shape.SetSimulatePhysics(true);
    Shape.SetUseCCD(true);
    Shape.SetPhysicsLinearVelocity(Rock->Velocity);
    Shape.SetPhysicsAngularVelocityInRadians(Rock->AngularVelocity);
    Shape.WakeAllRigidBodies();
}

void AGHFallenRock::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* Body = Cast<UPrimitiveComponent>(GetRootComponent());
    if (!Body || !Body->IsAnyRigidBodyAwake()) return;
    const FVector Down = (Origin - Body->GetCenterOfMass()).GetSafeNormal();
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
