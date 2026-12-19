#include "Inventory/GHGroundItem.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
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
}

AGHGroundItem* AGHGroundItem::Drop(AGHPlanetCharacter& Character, FGHBagSlot Stack)
{
    if (!Character.HasAuthority()) return nullptr;
    const FVector Origin = Character.GetActorLocation(), Up = Character.GetActorUpVector();
    auto* World = Character.GetWorld();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(GroundItem),true,&Character);
    for (double Turn : {0.,60.,-60.,120.,-120.,180.})
    {
        const FVector Forward = Character.GetActorForwardVector().RotateAngleAxis(Turn,Up);
        const FVector Start = Origin + Forward * 90;
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit,Start,Start-Up*195,ECC_Visibility,Query) ||
            Hit.ImpactNormal.Dot(Up) < .48) continue;
        const FVector Pos = Hit.ImpactPoint + Hit.ImpactNormal * 16;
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
    return !GetWorld()->LineTraceTestByChannel(Start,GetActorLocation(),ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(PickUpItem),false,&Character));
}

void AGHGroundItem::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode() == NM_DedicatedServer) return;
    auto* Cube = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!Cube) return;
    const auto Add = [&](FVector Size, FColor Tint)
    {
        auto* Part = NewObject<UStaticMeshComponent>(this);
        Part->SetStaticMesh(Cube);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetupAttachment(GetRootComponent());
        Part->SetRelativeScale3D(Size/100.);
        if (auto* Mat = Part->CreateDynamicMaterialInstance(0))
            Mat->SetVectorParameterValue(TEXT("Color"),FLinearColor(Tint));
        Part->RegisterComponent();
    };
    Add({29,32,27},FColor(27,73,91));
    Add({30,6,28},FColor(44,247,225));
    Add({6,33,28},FColor(245,186,75));
}
