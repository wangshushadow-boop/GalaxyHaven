#include "UI/Surface/SGHPlanetView.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHHomeBuilding.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Facility/GHFieldStation.h"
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
#include "Planet/GHPlanetWater.h"

namespace
{
    // 一个客户端世界共用当前 HomeScene。重开视图不叠灯，换星时随场景一起销毁。
    void InstallPlanetSun(AGHHomeScene& Scene)
    {
        if (Scene.FindComponentByClass<UDirectionalLightComponent>()) return;
        auto* Sun = NewObject<UDirectionalLightComponent>(&Scene, NAME_None, RF_Transient);
        Sun->SetMobility(EComponentMobility::Movable);
        Sun->SetWorldRotation(FVector(-.71, -.26, -.65).Rotation());
        Sun->SetIntensity(3.4f);
        Sun->SetLightColor(FColor(255, 250, 237));
        Sun->SetCastShadows(true);
        Sun->SetDynamicShadowDistanceMovableLight(12000.f);
        Sun->SetForwardShadingPriority(1);
        Sun->RegisterComponent();
    }
}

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
    SceneryMaterial.Reset(LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/GalaxyHaven/Terrain/M_GHScenery.M_GHScenery")));
    if (Ground) GroundMaterial.Reset(UMaterialInstanceDynamic::Create(Ground,GetTransientPackage()));
    if (State && TerrainMaterial.IsValid() && GroundMaterial.IsValid() && SceneryMaterial.IsValid())
    {
        Terrain = State->Planet().Terrain();
        Scene = State->Planet().Open();
    }
    if (Scene.IsValid())
    {
        InstallPlanetSun(*Scene);
        if (bNetworkPlayer)
        {
            for (auto* Character : TActorRange<AGHPlanetCharacter>(World)) DecorateActor(Character);
            for (auto* Item : TActorRange<AGHGroundItem>(World)) DecorateActor(Item);
            for (auto* Chest : TActorRange<AGHStorageChest>(World)) DecorateActor(Chest);
            for (auto* Station : TActorRange<AGHFieldStation>(World)) DecorateActor(Station);
            SpawnHandle = World->AddOnActorSpawnedHandler(
                FOnActorSpawned::FDelegate::CreateSP(this, &SGHPlanetView::DecorateActor));
            // 地表可以先于视图就绪。重回星图后复用已有的地表与角色。
            const auto RestoreSurface = [this](UDynamicMeshComponent* Surface, FIntVector Origin)
            {
                if (!Surface) return;
                // 重回星球时保留已有顶点色，但必须换到本次视图的材质实例。
                Surface->SetMaterial(0, Surface->ComponentHasTag(TEXT("HomeSurface")) ? GroundMaterial.Get() : SceneryMaterial.Get());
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
                Surface.SetMaterial(0, Surface.ComponentHasTag(TEXT("HomeSurface")) ? GroundMaterial.Get() : SceneryMaterial.Get());
                GH::Planet::ColorSurface(Mesh, Origin, *Terrain, Surface.ComponentHasTag(TEXT("HomeSurface")));
            });
        // 外壳和镜头补片共用未设置笔刷的母材质，只有可交互地表使用当前视图的动态实例。
        DistantPlanet = UGHDistantPlanet::Attach(*Scene, Terrain.ToSharedRef(), Ground);
        GH::Planet::BindVegetation(*Scene, Terrain.ToSharedRef(), SceneryMaterial.Get());
        UGHPlanetWater::Attach(*Scene, Terrain.ToSharedRef());
        Buildings.BindScene(*Scene, State->Planet().Structures().Pieces(), TerrainMaterial.Get());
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
    Buildings.UnbindScene();
    if (SpawnHandle.IsValid() && Player.IsValid() && Player->GetWorld())
    {
        Player->GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle);
        SpawnHandle.Reset();
    }
    if (Scene.IsValid() && !bNetworkPlayer)
    {
        auto* State = Scene->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (State && State->Planet().Scene() == Scene.Get()) State->Planet().Close();
        Scene.Reset();
    }
}
