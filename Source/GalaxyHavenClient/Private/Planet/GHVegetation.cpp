#include "Planet/GHPlanetMesh.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "UObject/StrongObjectPtr.h"

namespace GH::Planet
{
    namespace
    {
        using UE::Geometry::FDynamicMesh3;
        using UE::Geometry::FIndex3i;
        TAutoConsoleVariable<float> GrassDensity(TEXT("gh.GrassDensity"), .7f,
            TEXT("本机林下装饰密度，0 关闭，1 最密。"));

        // 用阔叶树两侧枝叶的最远投影近似遮阴范围，远近景切换时保持不变。
        double CrownRadius(const FTree& Tree) { return .32 * Tree.HeightM; }

        // 草丛按地表组件合批。只保留等待原型加载的最新变换，实例下标不作为持久编号。
        struct FGrassPatch
        {
            TWeakObjectPtr<UInstancedStaticMeshComponent> Visual;
            TArray<FTransform> Transforms;
            TArray<float> Colors;

            void Add(FVector Root, FVector Up, FVector Axis, double Scale, FLinearColor Color)
            {
                const auto Rotation = FRotationMatrix::MakeFromZX(Up, Axis).ToQuat();
                Transforms.Emplace(Rotation, Root * 100., FVector(Scale));
                Colors.Append({Color.R, Color.G, Color.B});
            }

            void Remove()
            {
                if (auto* Component = Visual.Get()) Component->DestroyComponent();
                Visual.Reset();
            }

            void Install(AGHHomeScene& Owner, UStaticMesh* Prototype)
            {
                if (!Prototype || Transforms.IsEmpty()) Remove();
                else
                {
                    auto* Component = Visual.Get();
                    if (!Component)
                    {
                        Component = NewObject<UInstancedStaticMeshComponent>(&Owner, NAME_None, RF_Transient);
                        Component->SetCanEverAffectNavigation(false);
                        Component->SetGenerateOverlapEvents(false);
                        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                        Component->SetCastShadow(false);
                        Component->SetWorldLocation(FrameFor(Owner.GetWorld()).CenterCm);
                        Component->SetStaticMesh(Prototype);
                        Component->SetCullDistances(3300, 4100);
                        Component->SetNumCustomDataFloats(3);
                        Visual = Component;
                    }
                    else Component->ClearInstances();
                    Component->AddInstances(Transforms, false, false, false);
                    Component->SetCustomData(0, Transforms.Num() - 1, Colors, true);
                    if (!Component->IsRegistered()) Component->RegisterComponent();
                }
                Transforms.Empty();
                Colors.Empty();
            }
        };

        // 树冠和其余林下装饰共用受光顶点色材质。尺寸先在星心局部空间用米计算。
        struct FPlants
        {
            FDynamicMesh3 Mesh;

            FPlants()
            {
                Mesh.EnableAttributes();
                Mesh.Attributes()->EnablePrimaryColors();
            }

            int32 Vertex(FVector P, FLinearColor Color)
            {
                Mesh.Attributes()->PrimaryColors()->AppendElement(FVector4f(Color.R,Color.G,Color.B,1));
                return Mesh.AppendVertex(P * 100.);
            }

            void Face(int32 A, int32 B, int32 C)
            {
                const FIndex3i T(A,B,C);
                Mesh.Attributes()->PrimaryColors()->SetTriangle(Mesh.AppendTriangle(T),T);
            }

            // 两圈顶点共用一套拓扑。树干收尖，树冠的轮廓、叶色和偏心由稳定编号决定。
            void Tree(const FTree& Item, const FEnvironment& Climate, uint32 Seed, bool bDetailed)
            {
                FRandomStream Random(int32(HashCombineFast(Seed, uint32(Item.Id))));
                const FVector Root = Item.RootM;
                const FVector Up = Root.GetSafeNormal();
                FVector U, V;
                Up.FindBestAxisVectors(U,V);
                U = U.RotateAngleAxis(Random.FRandRange(0.,360.),Up);
                const double H = Item.HeightM;
                const auto Layer = [&](FVector Base, double Height, double Radius, double Taper,
                    FLinearColor Tint, bool bCrown)
                {
                    const int32 Sides = bDetailed ? 7 : (bCrown ? 4 : 3);
                    const FVector Top = Base + Up*Height;
                    const int32 Bottom = Vertex(Base,Tint*.45f);
                    const int32 Peak = Vertex(Top,Tint);
                    const int32 Start = Mesh.VertexCount();
                    for (int32 I = 0; I < Sides; ++I)
                    {
                        const FVector Radial = U.RotateAngleAxis(360.*I/Sides,Up);
                        const FVector Offset = Radial*Radius*(bCrown ? Random.FRandRange(.86,1.1) : 1.);
                        Vertex(Base + Offset + Up*(bCrown ? .18*Height : 0.),Tint*.71f);
                        Vertex(Top + Offset*Taper - Up*(bCrown ? .34*Height : 0.),Tint);
                    }
                    for (int32 I = 0; I < Sides; ++I)
                    {
                        const int32 A = Start + 2*I, B = Start + 2*((I+1)%Sides);
                        Face(Bottom,A,B);
                        Face(A,A+1,B+1);
                        Face(A,B+1,B);
                        Face(Peak,B+1,A+1);
                    }
                };
                // 粗球面和真实根点之间有插值误差，远景只往下延长树干，树顶保持原高度。
                const double Buried = bDetailed ? .38 : 1.;
                Layer(Root-Up*Buried,H*.62+Buried,Item.RadiusM*1.12,.78,FColor(129,76,48),false);
                const bool bPine = Climate.TemperatureC < 10.;
                const float Wet = FMath::Clamp(float(Climate.Moisture)+Random.FRand()*.2f,0.f,1.f);
                const auto Leaf = FMath::Lerp(FLinearColor(FColor(189,151,56)),
                    FLinearColor(bPine ? FColor(32,111,98) : FColor(48,145,76)),Wet);
                if (!bDetailed)
                {
                    // 远景用单层树冠保留树种轮廓。朝向和叶色与近景共用同一颗树的随机序列。
                    const double Base = bPine ? .32 : .39;
                    Layer(Root+Up*(Base*H),(1.-Base)*H,(bPine ? .25 : .30)*H,bPine ? .39 : .78,Leaf,true);
                }
                else if (bPine)
                {
                    for (int32 I = 0; I < 3; ++I)
                        Layer(Root+Up*(H*(.32+.16*I)),.36*H,H*(.25-.045*I),.39,Leaf*(.80f+.13f*I),true);
                }
                else
                {
                    Layer(Root+Up*(.46*H),.54*H,.23*H,.82,Leaf,true);
                    for (double Sign : {-1.,1.})
                        Layer(Root+(Up*.39+U*(.15*Sign))*H,H*Random.FRandRange(.34,.49),.17*H,.78,Leaf*.85f,true);
                }
            }

            // 灌木的枝叶、贴地苔藓和碎石共用五边轮廓，底部埋入地表。
            void Mound(FVector P, FVector N, FVector Axis, double Radius, double Height,
                FLinearColor Color, FRandomStream& Random)
            {
                const int32 Bottom = Vertex(P - N * (.5 * Radius), Color * .3f);
                const int32 Top = Vertex(P + N * Height + Axis * (.18 * Radius), Color);
                const int32 Start = Mesh.VertexCount();
                for (int32 I = 0; I < 5; ++I)
                {
                    const FVector Side = Axis.RotateAngleAxis(72. * I, N);
                    Vertex(P + Side * (Radius * Random.FRandRange(.7, 1.1)) + N * (.25 * Height),
                        Color * .78f);
                }
                for (int32 I = 0; I < 5; ++I)
                {
                    const int32 A = Start + I, B = Start + (I + 1) % 5;
                    Face(Bottom, A, B);
                    Face(Top, B, A);
                }
            }

            // 一个候选只属于一个真实地表三角形。重心决定随机序列，局部改动不会重排邻近装饰。
            void GroundCover(const FDynamicMesh3& Surface, const FHomeTerrain& Field,
                TConstArrayView<int32> Crowns, double Density, FGrassPatch& Instances)
            {
                Instances.Transforms.Reset();
                Instances.Colors.Reset();
                const auto Seed = Field.DecorationSeed();
                const auto Trees = Field.Trees();
                const auto* Normals = Surface.Attributes()->PrimaryNormals();
                for (int32 I : Surface.TriangleIndicesItr())
                {
                    const FVector P = Surface.GetTriCentroid(I)*.01;
                    const FIntVector Key(FMath::RoundToInt32(P.X*100.),FMath::RoundToInt32(P.Y*100.),FMath::RoundToInt32(P.Z*100.));
                    FRandomStream Random(int32(HashCombineFast(Seed,GetTypeHash(Key))));
                    // 按三角形实际面积控制每平方米候选量，先做廉价筛选。
                    if (Random.FRand() >= Density*Surface.GetTriArea(I)*.00003) continue;
                    const FVector Up = P.GetSafeNormal();
                    const auto T = Surface.GetTriangle(I);
                    const auto Sum = Normals->GetElement(T.A) + Normals->GetElement(T.B) + Normals->GetElement(T.C);
                    const FVector N = FVector(Sum).GetSafeNormal();
                    if (Up.Dot(N) < .75) continue;
                    FEnvironment Env;
                    if (FMath::Abs(P.Size() - Field.Radius() - Field.SurfaceHeight(Up, &Env)) > .35 ||
                        Env.WaterBed() || Field.IsReserved(P)) continue;
                    const auto Material = Field.SurfaceMaterial(P, N);
                    if (Material != Inventory::Soil && Material != Inventory::Stone) continue;

                    double Shade = 0.;
                    bool bTrunk = false;
                    for (int32 Slot : Crowns)
                    {
                        const auto& Tree = Trees[Slot];
                        const double D2 = FVector::DistSquared(P, Tree.RootM);
                        if (D2 < FMath::Square(Tree.RadiusM + .1)) { bTrunk = true; break; }
                        Shade = FMath::Max(Shade, 1. - D2 / FMath::Square(CrownRadius(Tree)));
                    }
                    if (bTrunk) continue;

                    // 同一点只选一种装饰。深土缓坡长草，湿润树下偏向灌木和苔藓，裸地多碎石。
                    const double Gentle = FMath::SmoothStep(.75, .95, Up.Dot(N)) *
                        (1. - FMath::SmoothStep(.2, .8, Env.RegionalGrade));
                    const double Soil = Material == Inventory::Soil ? FMath::SmoothStep(.08, .8, Env.SoilDepthM) : 0.;
                    const double Wet = FMath::Clamp(Env.Moisture * (1. + FMath::PerlinNoise3D(P*.16)), 0., 1.) *
                        FMath::SmoothStep(-3., 6., Env.TemperatureC);
                    const double Growth = Wet * Soil * Gentle;
                    const double Shrub = Growth * (.025 + .1 * Shade);
                    const double Grass = Shrub + Growth * (.78 - .67 * Shade);
                    const double Moss = Grass + Wet * (.08 + .52 * Shade);
                    const double Roll = Random.FRand();
                    if (Roll >= Moss + .18 * (1. - Soil * Gentle)) continue;

                    const float Canopy = float(1. - .4 * Shade);
                    FVector U,V;
                    N.FindBestAxisVectors(U,V);
                    U = U.RotateAngleAxis(Random.FRandRange(0.,360.),N);
                    if (Roll < Shrub)
                    {
                        const double R = Random.FRandRange(.18, .32);
                        Mound(P, N, U, R, R * 1.9, FLinearColor(FColor(78, 147, 62)) * Canopy, Random);
                        Mound(P + U * R, N, -U, R * .78, R * 1.2, FLinearColor(FColor(114, 166, 68)) * Canopy, Random);
                    }
                    else if (Roll < Grass)
                    {
                        const auto Color = FMath::Lerp(FLinearColor(FColor(223,181,87)),
                            FLinearColor(FColor(119,196,76)),float(Env.Moisture)) * Canopy;
                        Instances.Add(P-N*.025, Up, U, Random.FRandRange(.65,1.2), Color);
                    }
                    else if (Roll < Moss)
                        Mound(P, N, U, Random.FRandRange(.15, .32), .045, FLinearColor(FColor(94, 137, 55)) * Canopy, Random);
                    else
                        Mound(P, N, U, Random.FRandRange(.07, .16), .11, FLinearColor(FColor(153, 143, 126)) * Canopy, Random);
                }
            }
        };

        // 树按邻近位置合批，林下装饰跟随各地表组件。显示网格不参与物理、寻路或生成摘要。
        struct FVegetation : TSharedFromThis<FVegetation>
        {
            using FVisual = TWeakObjectPtr<UDynamicMeshComponent>;
            struct FGrove
            {
                TArray<int32> Indices;
                FVisual Visual;
            };
            enum class EDetail : uint8 { Removed, Distant, Detailed };
            struct FTreeView
            {
                int32 Grove;
                EDetail Detail = EDetail::Removed;
            };
            struct FGround
            {
                FVisual Visual;
                FGrassPatch Grass;
                TArray<int32> Nearby;
                TArray<int32> Crowns;

                void Remove()
                {
                    if (auto* Component = Visual.Get()) Component->DestroyComponent();
                    Grass.Remove();
                }
            };
            TWeakObjectPtr<AGHHomeScene> Scene;
            TSharedRef<const FHomeTerrain> Field;
            TStrongObjectPtr<UMaterialInterface> Material;
            TStrongObjectPtr<UStaticMesh> GrassMesh;
            TSharedPtr<FStreamableHandle> GrassLoad;
            TArray<FGrove> Groves;
            TArray<FTreeView> TreeViews;
            TMap<FChunkKey,TArray<int32>> Roots;
            double MaxCrownM = 0.;
            TMap<FVisual,FGround> GroundBySurface;

            static FIntVector Cell(FVector P, double Size)
            {
                return {FMath::FloorToInt32(P.X / Size), FMath::FloorToInt32(P.Y / Size), FMath::FloorToInt32(P.Z / Size)};
            }

            FVegetation(AGHHomeScene& Owner, TSharedRef<const FHomeTerrain> Terrain, UMaterialInterface* Colors)
                : Scene(&Owner), Field(MoveTemp(Terrain)), Material(Colors)
            {
                const auto Trees = Field->Trees();
                TMap<FIntVector,int32> ByCell;
                TreeViews.Reserve(Trees.Num());
                // 一组覆盖四个区块的边长，远处的稀疏林地也只提交一份网格。
                constexpr double GroveSizeM = 4.*FHomeTerrain::ChunkSize;
                for (int32 I = 0; I < Trees.Num(); ++I)
                {
                    const auto& Tree = Trees[I];
                    Roots.FindOrAdd(Cell(Tree.RootM, FHomeTerrain::ChunkSize)).Add(I);
                    MaxCrownM = FMath::Max(MaxCrownM, CrownRadius(Tree));
                    const int32 Index = ByCell.FindOrAdd(Cell(Tree.RootM, GroveSizeM), Groves.Num());
                    if (Index == Groves.Num()) Groves.AddDefaulted();
                    Groves[Index].Indices.Add(I);
                    TreeViews.Add(FTreeView{Index});
                }
            }

            void Install(FVisual& Ref, FDynamicMesh3&& Mesh, float CullDistance)
            {
                auto* Visual = Ref.Get();
                if (!Mesh.TriangleCount())
                {
                    if (Visual) Visual->DestroyComponent();
                    Ref.Reset();
                    return;
                }
                if (!Visual)
                {
                    Visual = MakeScenery(*Scene.Get(), Material.Get());
                    Visual->SetCullDistance(CullDistance);
                    Ref = Visual;
                }
                UE::Geometry::FMeshNormals::InitializeOverlayToPerVertexNormals(Mesh.Attributes()->PrimaryNormals(), false);
                Visual->SetMesh(MoveTemp(Mesh));
                if (!Visual->IsRegistered()) Visual->RegisterComponent();
            }

            void DrawGrove(FGrove& Grove)
            {
                const auto Trees = Field->Trees();
                FPlants Batch;
                for (const int32 I : Grove.Indices)
                {
                    const auto Detail = TreeViews[I].Detail;
                    if (Detail == EDetail::Removed) continue;
                    const auto& Tree = Trees[I];
                    Batch.Tree(Tree,Field->Environment(Tree.RootM),Field->DecorationSeed(),Detail == EDetail::Detailed);
                }
                Install(Grove.Visual,MoveTemp(Batch.Mesh),0.f);
            }

            void SyncTrees(TConstArrayView<int32> Slots)
            {
                const auto* Owner = Scene.Get();
                if (!Owner) return;
                // 只有开场和整批快照需要检查所有树木。进出区块和砍伐只访问变更槽位。
                const auto Trees = Field->Trees();
                TSet<int32> Dirty;
                TSet<int32> ChangedCrowns;
                const int32 Count = Slots.IsEmpty() ? Trees.Num() : Slots.Num();
                for (int32 N = 0; N < Count; ++N)
                {
                    const int32 I = Slots.IsEmpty() ? N : Slots[N];
                    const int32 Id = Trees[I].Id;
                    const auto Detail = Field->TreeRemoved(Id) ? EDetail::Removed :
                        Owner->IsTreeActive(Id) ? EDetail::Detailed : EDetail::Distant;
                    if (TreeViews[I].Detail == Detail) continue;
                    if (Detail == EDetail::Removed || TreeViews[I].Detail == EDetail::Removed)
                        ChangedCrowns.Add(I);
                    TreeViews[I].Detail = Detail;
                    Dirty.Add(TreeViews[I].Grove);
                }
                for (const int32 Index : Dirty) DrawGrove(Groves[Index]);
                if (ChangedCrowns.IsEmpty()) return;
                // 换精度不改变遮阴。只复查树冠相交的驻留地表，批量移除时每块最多重绘一次。
                for (auto& Pair : GroundBySurface)
                {
                    auto* Surface = Pair.Key.Get();
                    if (!Surface || !Surface->IsRegistered()) continue;
                    if (Pair.Value.Nearby.ContainsByPredicate([&](int32 I) { return ChangedCrowns.Contains(I); }))
                        Surface->ProcessMesh([&](const FDynamicMesh3& Mesh) { DrawGround(Pair.Value, Mesh, false); });
                }
            }

            void RemoveGround(UDynamicMeshComponent& Component)
            {
                FGround Ground;
                if (GroundBySurface.RemoveAndCopyValue(&Component, Ground)) Ground.Remove();
            }

            void OnGrassReady()
            {
                if (!Scene.IsValid()) return;
                GrassMesh.Reset(GrassLoad->GetLoadedAsset<UStaticMesh>());
                GrassLoad.Reset();
                // 卸块已移除对应批次。加载期间发生的挖填或伐木只留下最后一组变换。
                for (auto& Pair : GroundBySurface)
                {
                    auto* Surface = Pair.Key.Get();
                    if (Surface && Surface->IsRegistered())
                        Pair.Value.Grass.Install(*Scene.Get(), GrassMesh.Get());
                }
            }

            void DrawGround(FGround& Ground, const FDynamicMesh3& Surface, bool bNewMesh)
            {
                const auto Trees = Field->Trees();
                auto Live = Ground.Nearby.FilterByPredicate([&](int32 I) { return !Field->TreeRemoved(Trees[I].Id); });
                // 挖填冲毁树根时，新地表可能已经按本次移除结果绘制。
                if (!bNewMesh && Live == Ground.Crowns) return;
                Ground.Crowns = MoveTemp(Live);
                FPlants Batch;
                const float Density = FMath::Clamp(GrassDensity.GetValueOnGameThread(), 0.f, 1.f);
                Batch.GroundCover(Surface, *Field, Ground.Crowns, Density, Ground.Grass);
                Install(Ground.Visual, MoveTemp(Batch.Mesh), 4100.f);
                if (!GrassLoad) Ground.Grass.Install(*Scene.Get(), GrassMesh.Get());
            }

            void UpdateGround(UDynamicMeshComponent& Component, const FDynamicMesh3& Surface)
            {
                if (GrassDensity.GetValueOnGameThread() <= 0.f || !Component.ComponentHasTag(TEXT("HomeSurface"))) return;
                // 通知早于 SetMesh。由传入网格计算局部米制范围，连同相邻块的树冠一起筛选。
                const auto Box = Surface.GetBounds();
                const FBox BoundsM(Box.Min * .01, Box.Max * .01);
                auto& Ground = GroundBySurface.FindOrAdd(&Component);
                Ground.Nearby.Reset();
                const auto Trees = Field->Trees();
                if (const auto Range = FChunkBox::Query(BoundsM, MaxCrownM))
                    Range->Visit([&](FChunkKey Key)
                    {
                        const auto* Slots = Roots.Find(Key);
                        if (!Slots) return;
                        for (int32 I : *Slots)
                            if (BoundsM.ComputeSquaredDistanceToPoint(Trees[I].RootM) < FMath::Square(CrownRadius(Trees[I])))
                                Ground.Nearby.Add(I);
                    });
                // 当前没有装饰也保留地表弱引用，砍树后林下空地可能长草。
                DrawGround(Ground, Surface, true);
            }

            void RefreshGround(IConsoleVariable*)
            {
                if (!Scene.IsValid()) return;
                if (GrassDensity.GetValueOnGameThread() <= 0.f)
                {
                    for (auto& Pair : GroundBySurface) Pair.Value.Remove();
                    GroundBySurface.Reset();
                    return;
                }
                if (!GrassMesh.IsValid() && !GrassLoad)
                    GrassLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(
                        FSoftObjectPath(TEXT("/Game/GalaxyHaven/Terrain/SM_GHGrass.SM_GHGrass")),
                        FStreamableDelegate::CreateSP(AsShared(), &FVegetation::OnGrassReady));
                TInlineComponentArray<UDynamicMeshComponent*> Components(Scene.Get());
                for (auto* Component : Components)
                    if (Component->IsRegistered() && Component->ComponentHasTag(TEXT("HomeSurface")))
                        Component->ProcessMesh([&](const FDynamicMesh3& Mesh) { UpdateGround(*Component, Mesh); });
            }
        };
    }

    void BindVegetation(AGHHomeScene& Scene, TSharedRef<const FHomeTerrain> Field, UMaterialInterface* Material)
    {
        // 场景持有显示批次。重返星球复用同一份订阅，首次绑定较晚时主动补齐。
        if (Scene.OnTreeSlotsChanged.IsBound()) return;
        auto View = MakeShared<FVegetation>(Scene,MoveTemp(Field),Material);
        Scene.OnTreeSlotsChanged.AddSP(View, &FVegetation::SyncTrees);
        Scene.OnSurfaceRemoved.AddLambda([View](FIntVector, UDynamicMeshComponent& Surface)
        {
            View->RemoveGround(Surface);
        });
        Scene.OnSurfaceBuilt.AddLambda([View](UDynamicMeshComponent& Component, FDynamicMesh3& Mesh, FIntVector)
        {
            View->UpdateGround(Component,Mesh);
        });
        GrassDensity->OnChangedDelegate().AddSP(View,&FVegetation::RefreshGround);
        if (Scene.IsReady()) View->SyncTrees({});
        // 分帧安装期间也可能首次打开视图，补齐订阅前已经装好的地表。
        View->RefreshGround(nullptr);
    }
}
