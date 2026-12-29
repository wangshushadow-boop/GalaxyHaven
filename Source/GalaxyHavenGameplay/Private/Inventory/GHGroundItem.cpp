#include "Inventory/GHGroundItem.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"

AGHGroundItem::AGHGroundItem()
{
    bReplicates = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Parcel")));
}

void AGHGroundItem::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHGroundItem,Contents);
    DOREPLIFETIME(AGHGroundItem,StockMaterial);
    DOREPLIFETIME(AGHGroundItem,StockShape);
}

AGHGroundItem* AGHGroundItem::Drop(AGHPlanetCharacter& Character, FGHBagSlot Stack)
{
    if (!Character.HasAuthority()) return nullptr;
    const FVector Origin = Character.GetActorLocation(), Up = Character.GetActorUpVector();
    auto* World = Character.GetWorld();
    constexpr double Offset = 90., Lift = 16.;
    const FVector Probe = Up*195.;
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr;
        Scene && !Scene->EnsureMovement(Origin, Origin - Probe, Offset + Lift)) return nullptr;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(GroundItem),true,&Character);
    for (double Turn : {0.,60.,-60.,120.,-120.,180.})
    {
        const FVector Forward = Character.GetActorForwardVector().RotateAngleAxis(Turn,Up);
        const FVector Start = Origin + Forward * Offset;
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit,Start,Start-Probe,ECC_Visibility,Query) ||
            Hit.ImpactNormal.Dot(Up) < .48) continue;
        const FVector Pos = Hit.ImpactPoint + Hit.ImpactNormal * Lift;
        if (World->LineTraceTestByChannel(Origin,Pos,ECC_Visibility,Query)) continue;
        auto* Item = World->SpawnActor<AGHGroundItem>(Pos,FRotationMatrix::MakeFromZX(Hit.ImpactNormal,Forward).Rotator());
        if (Item) Item->Contents = Stack;
        return Item;
    }
    return nullptr;
}

bool AGHGroundItem::InReach(const AGHPlanetCharacter& Character) const
{
    const FVector Start = Character.GetActorLocation();
    if (FVector::DistSquared(Start,GetActorLocation()) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::PickupReach))) return false;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr;
        Scene && !Scene->EnsureMovement(Start, GetActorLocation(), 1.)) return false;
    return !GetWorld()->LineTraceTestByChannel(Start,GetActorLocation(),ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(PickUpItem),false,&Character));
}
