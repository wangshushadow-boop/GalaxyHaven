#include "UI/Surface/SGHPlanetView.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHHomeBuilding.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHGroundItem.h"
#include "Inventory/GHStorageChest.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Planet/GHDistantPlanet.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMesh.h"

void SGHPlanetView::OpenScene(APlayerController& Controller)
{
    auto* World = Controller.GetWorld();
    ConfigureBuildTools(*World);
    bNetworkPlayer = Controller.GetNetMode() == NM_Client;
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    TerrainMaterial.Reset(LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly")));
    auto* Ground = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/GalaxyHaven/Terrain/M_GHBrushGround.M_GHBrushGround"));
    if (Ground) GroundMaterial.Reset(UMaterialInstanceDynamic::Create(Ground,GetTransientPackage()));
    if (State && TerrainMaterial.IsValid() && GroundMaterial.IsValid())
    {
        Terrain = State->Home().Terrain();
        Scene = State->Home().Open();
    }
    if (Scene.IsValid())
    {
        if (bNetworkPlayer)
        {
            for (auto* Character : TActorRange<AGHPlanetCharacter>(World)) DecorateActor(Character);
            for (auto* Item : TActorRange<AGHGroundItem>(World)) DecorateActor(Item);
            for (auto* Chest : TActorRange<AGHStorageChest>(World)) DecorateActor(Chest);
            Scene->OnChestChanged.AddSP(this, &SGHPlanetView::DecorateActor);
            SpawnHandle = World->AddOnActorSpawnedHandler(
                FOnActorSpawned::FDelegate::CreateSP(this, &SGHPlanetView::DecorateActor));
            // 地表可以先于视图就绪。重回星图后复用已有的地表与角色。
            const auto RestoreSurface = [this](UDynamicMeshComponent* Surface, FIntVector Origin)
            {
                if (!Surface) return;
                // 重回星球时保留已有顶点色，但必须换到本次视图的材质实例。
                Surface->SetMaterial(0, Surface->ComponentHasTag(TEXT("HomeSurface")) ? GroundMaterial.Get() : TerrainMaterial.Get());
                if (Surface->GetMesh()->Attributes()->HasPrimaryColors()) return;
                GH::Planet::ColorSurface(*Surface->GetMesh(), Origin, *Terrain, Surface->ComponentHasTag(TEXT("HomeSurface")));
                Surface->NotifyMeshUpdated();
            };
            TInlineComponentArray<UDynamicMeshComponent*> Surfaces(Scene.Get());
            for (auto* Surface : Surfaces)
                if (Surface->ComponentHasTag(TEXT("HomeSurface"))) RestoreSurface(Surface, FIntVector(0));
            for (auto* Actor : TActorRange<AGHFallenRock>(World))
                if (const auto* Rock = Actor->GetRock())
                    RestoreSurface(Cast<UDynamicMeshComponent>(Actor->GetRootComponent()), Rock->Origin);
            for (auto* Group : TActorRange<AGHBuildingDebris>(World))
                Buildings.AddDebris(*Group, TerrainMaterial.Get());
        }
        Scene->OnSurfaceBuilt.AddSPLambda(this,
            [this](UDynamicMeshComponent& Surface, UE::Geometry::FDynamicMesh3& Mesh, FIntVector Origin)
            {
                Surface.SetMaterial(0, Surface.ComponentHasTag(TEXT("HomeSurface")) ? GroundMaterial.Get() : TerrainMaterial.Get());
                GH::Planet::ColorSurface(Mesh, Origin, *Terrain, Surface.ComponentHasTag(TEXT("HomeSurface")));
            });
        DistantPlanet = UGHDistantPlanet::Attach(*Scene, Terrain.ToSharedRef(), TerrainMaterial.Get());
        GH::Planet::BindVegetation(*Scene, Terrain.ToSharedRef(), TerrainMaterial.Get());
        GH::Building::FBuildingView::BindScene(*Scene, State->Structures().Pieces(), TerrainMaterial.Get());
        Scene->OnDebrisAdded.AddSPLambda(this, [this](AGHBuildingDebris& Group)
        {
            Buildings.AddDebris(Group, TerrainMaterial.Get());
        });
    }
}

void SGHPlanetView::CloseScene()
{
    if (DistantPlanet.IsValid()) DistantPlanet->SetOrbitEye({});
    ReleaseCamera();
    if (SpawnHandle.IsValid() && Player.IsValid() && Player->GetWorld())
    {
        Player->GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle);
        SpawnHandle.Reset();
    }
    if (Scene.IsValid() && !bNetworkPlayer)
    {
        auto* State = Scene->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (State && State->Home().Scene() == Scene.Get()) State->Home().Close();
        Scene.Reset();
    }
}
