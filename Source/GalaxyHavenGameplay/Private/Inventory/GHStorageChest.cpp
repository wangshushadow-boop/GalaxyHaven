#include "Inventory/GHStorageChest.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"

AGHStorageChest::AGHStorageChest()
{
    bReplicates = true;
    auto* Body = CreateDefaultSubobject<UBoxComponent>(TEXT("Chest"));
    Body->InitBoxExtent(FVector(30,50,31));
    Body->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    SetRootComponent(Body);
}

AGHStorageChest* AGHStorageChest::Build(AGHPlanetCharacter& Builder)
{
    if (!Builder.HasAuthority() || !Builder.Actions().Allows(EGHMotion::Interact)) return nullptr;
    auto* World = Builder.GetWorld();
    const FVector Up = Builder.GetActorUpVector();
    const FVector Origin = Builder.GetActorLocation();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(ChestPlacement),true,&Builder);
    // 从正前方开始检查附近空位，沿球面重力方向落地，不能隔墙放置。
    for (double Turn : {0.,45.,-45.,90.,-90.,135.,-135.,180.})
    {
        const FVector Forward = Builder.GetActorForwardVector().RotateAngleAxis(Turn,Up);
        const FVector Start = Origin + Forward * 170 + Up * 80;
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit,Start,Start - Up * 320,ECC_Visibility,Query) ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Hit.ImpactNormal.Dot(Up) < .72 ||
            FVector::DistSquared(Hit.ImpactPoint,Origin) > 260.*260.) continue;
        const auto Pose = FRotationMatrix::MakeFromZX(Hit.ImpactNormal,Forward).ToQuat();
        const FVector Center = Hit.ImpactPoint + Hit.ImpactNormal * 30;
        FCollisionObjectQueryParams Obstructions(ECC_WorldDynamic);
        Obstructions.AddObjectTypesToQuery(ECC_PhysicsBody);
        Obstructions.AddObjectTypesToQuery(ECC_Pawn);
        if (World->LineTraceTestByChannel(Origin,Center,ECC_Visibility,Query) ||
            World->OverlapAnyTestByObjectType(Center,Pose,Obstructions,FCollisionShape::MakeBox(FVector(31,51,32)))) continue;
        FActorSpawnParameters Params;
        Params.Owner = Builder.GetController();
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        return World->SpawnActor<AGHStorageChest>(Center,Pose.Rotator(),Params);
    }
    return nullptr;
}

bool AGHStorageChest::InReach(const AGHPlanetCharacter& Character) const
{
    const FVector Start = Character.GetActorLocation();
    if (FVector::DistSquared(Start,GetActorLocation()) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::ChestReach))) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ChestAccess),false,&Character);
    Query.AddIgnoredActor(this);
    return !GetWorld()->LineTraceTestByChannel(Start,GetActorLocation(),ECC_Visibility,Query);
}
