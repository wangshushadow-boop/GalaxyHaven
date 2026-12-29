#include "UI/Surface/SGHPlanetView.h"
#include "Facility/GHFieldStation.h"
#include "Inventory/GHGroundItem.h"
#include "Inventory/GHStorageChest.h"
#include "Journey/GHCampView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"

static void DrawPickup(AActor* Actor)
{
    const auto* Chest = Cast<AGHStorageChest>(Actor);
    if (Chest && !Chest->IsAreaActive())
    {
        TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
        for (auto* Part : Parts)
            if (Part->ComponentHasTag(TEXT("ChestView"))) Part->DestroyComponent();
        return;
    }
    // 重回星球时物件可能还在，外观随物件保留。
    if (Actor->FindComponentByClass<UStaticMeshComponent>()) return;
    auto* Cube = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!Cube) return;
    const auto Piece = [&](FVector Size, FColor Color, FVector Offset = FVector::ZeroVector)
    {
        checkSlow(!Chest || (AGHStorageChest::LocalRegionBounds().IsInsideOrOn(Offset - Size * .5) &&
            AGHStorageChest::LocalRegionBounds().IsInsideOrOn(Offset + Size * .5)));
        auto* Part = NewObject<UStaticMeshComponent>(Actor);
        if (Chest) Part->ComponentTags.Add(TEXT("ChestView"));
        Part->SetStaticMesh(Cube);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetupAttachment(Actor->GetRootComponent());
        Part->SetRelativeLocation(Offset);
        Part->SetRelativeScale3D(Size/100.);
        if (auto* Material = Part->CreateDynamicMaterialInstance(0))
            Material->SetVectorParameterValue(TEXT("Color"),FLinearColor(Color));
        Part->RegisterComponent();
    };
    if (!Chest)
    {
        Piece({29,32,27},FColor(27,73,91));
        Piece({30,6,28},FColor(44,247,225));
        Piece({6,33,28},FColor(245,186,75));
        return;
    }
    Piece({57,98,45},FColor(152,83,42),{0,0,-8});
    Piece({60,100,15},FColor(194,123,62),{0,0,23});
    for (double Y : {-36.,36.}) Piece({61,7,63},FColor(38,62,76),{0,Y,0});
    Piece({5,16,18},FColor(251,177,61),{-30,0,13});
    Piece({2,5,8},FColor(36,54,69),{-33,0,13});
}

void SGHPlanetView::DecorateActor(AActor* Actor)
{
    // 实例只绑定一次，回调不持有视图。先到的物件立即对齐，后到的由自身进场回调刷新。
    if (auto* Character = Cast<AGHPlanetCharacter>(Actor))
    {
        if (!GH::Planet::FExplorerSuit::Dress(*Character)) bCharacterFailed = true;
    }
    else if (auto* Chest = Cast<AGHStorageChest>(Actor))
    {
        if (Chest->Display.IsBound()) return;
        Chest->Display.BindLambda([](AGHStorageChest& Source) { DrawPickup(&Source); });
        if (Chest->HasActorBegunPlay()) DrawPickup(Chest);
    }
    else if (auto* Station = Cast<AGHFieldStation>(Actor))
    {
        if (Station->Display.IsBound()) return;
        Station->Display.BindStatic(&GH::Camp::DrawStation);
        if (Station->HasActorBegunPlay()) GH::Camp::DrawStation(*Station, false);
    }
    else if (Actor->IsA<AGHGroundItem>()) DrawPickup(Actor);
}
