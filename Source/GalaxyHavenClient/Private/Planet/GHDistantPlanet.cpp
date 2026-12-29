#include "Planet/GHDistantPlanet.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHOrbitDetail.h"
#include "Planet/GHPlanetMesh.h"
#include "Planet/GHPlanetShell.h"
#include "Async/Async.h"
#include "Components/DynamicMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "UDynamicMesh.h"

namespace GH::Planet
{
    struct FDistantView
    {
        explicit FDistantView(TSharedRef<const FHomeTerrain> Terrain) : Field(MoveTemp(Terrain)) {}
        TSharedRef<const FHomeTerrain> Field;
        TSet<FChunkKey> Installed;
        FOrbitDetail Detail;
        TFuture<TUniquePtr<FPlanetShell>> Work;
        TUniquePtr<FPlanetShell> Shell;
        TSet<FChunkKey> Changed;
        TMap<FChunkKey, TUniquePtr<UE::Geometry::FDynamicMesh3>> Removed;

        void FinishHandover(AGHHomeScene& Scene, UMaterialInterface* Material)
        {
            // 初次构网期间也可能回收地表。先让角色近景或镜头补片接手，否则等粗面真正装好。
            const auto NeedsOld = [&](FChunkKey Key)
            {
                return !Installed.Contains(Key) && !Detail.Covered.Contains(Key) && (!Shell || Shell->NeedsCover(Key));
            };
            for (auto It = Detail.Retired.CreateIterator(); It; ++It)
            {
                if (NeedsOld(It.Key()) && !Removed.Contains(It.Key())) continue;
                if (auto* Old = It.Value().Get()) Old->DestroyComponent();
                It.RemoveCurrent();
            }
            for (auto& Pair : Removed)
            {
                if (!NeedsOld(Pair.Key)) continue;
                auto* Visual = MakeScenery(Scene, Material);
                Visual->SetMesh(MoveTemp(*Pair.Value));
                Visual->RegisterComponent();
                Detail.Retired.Add(Pair.Key, Visual);
            }
            Removed.Reset();
        }
    };
}

UGHDistantPlanet::UGHDistantPlanet()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UGHDistantPlanet* UGHDistantPlanet::Attach(AGHHomeScene& Scene,
    TSharedRef<const GH::Planet::FHomeTerrain> Terrain, UMaterialInterface* Material)
{
    using namespace GH::Planet;
    if (auto* Existing = Scene.FindComponentByClass<UGHDistantPlanet>()) return Existing;
    auto* Component = NewObject<UGHDistantPlanet>(&Scene);
    Component->Colors = Material;
    Component->View = MakeShared<FDistantView>(MoveTemp(Terrain));
    auto& State = *Component->View;
    State.Installed = Scene.InstalledTerrainKeys();
    // 后台只接收独立的天然快照与键集合。关场后任务结束时自行释放结果。
    State.Work = Async(EAsyncExecution::ThreadPool,
        [Source = State.Field->GeometrySnapshot(ESurfaceSource::Natural), Keys = State.Installed]() mutable
        {
            return MakeUnique<FPlanetShell>(Source, MoveTemp(Keys));
        });
    Scene.OnTerrainCoverage.AddUObject(Component, &ThisClass::CoverageChanged);
    Scene.OnSurfaceRemoved.AddUObject(Component, &ThisClass::SurfaceRemoved);
    Scene.OnTerrainInvalidated.AddUObject(Component, &ThisClass::TerrainInvalidated);
    Component->RegisterComponent();
    return Component;
}

void UGHDistantPlanet::CoverageChanged(TConstArrayView<FIntVector> Added, TConstArrayView<FIntVector> Removed)
{
    for (const auto Key : Added)
    {
        View->Installed.Add(Key);
        View->Detail.Discard(Key);
    }
    for (const auto Key : Removed) View->Installed.Remove(Key);
    View->Changed.Append(Added);
    View->Changed.Append(Removed);
}

void UGHDistantPlanet::SurfaceRemoved(FIntVector Key, UDynamicMeshComponent& Surface)
{
    // 挖空的块仍在安装集内，必须立即消失。回收时只接管待销毁组件的网格，碰撞照常释放。
    if (!View->Installed.Contains(Key))
        View->Removed.Add(Key, Surface.GetDynamicMesh()->ExtractMesh());
}

void UGHDistantPlanet::TerrainInvalidated(TConstArrayView<FIntVector> Keys)
{
    if (!IsReady()) return;
    View->Detail.Invalidate(Keys);
}

bool UGHDistantPlanet::IsReady() const
{
    return View && View->Shell && View->Shell->IsReady();
}

void UGHDistantPlanet::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    auto* Scene = Cast<AGHHomeScene>(GetOwner());
    if (!View || !IsValid(Scene)) return;
    if (!View->Shell)
    {
        if (!View->Work.IsReady())
        {
            View->FinishHandover(*Scene, Colors.Get());
            return;
        }
        View->Shell = View->Work.Consume();
    }
    if (IsReady() && Scene->IsReady())
        View->Detail.Update(*Scene, *View->Field, Colors.Get(), View->Installed, OrbitEye);
    // 本帧全部进出按键合并。镜头补片转为真实地表时，粗面不会在中途闪现。
    View->Changed.Append(View->Detail.Changed);
    View->Detail.Changed.Reset();
    for (const auto Key : View->Changed)
        View->Shell->SetCovered(Key, View->Installed.Contains(Key) || View->Detail.Covered.Contains(Key));
    View->Changed.Reset();
    View->Shell->Flush(*Scene, Colors.Get());
    View->FinishHandover(*Scene, Colors.Get());
}
