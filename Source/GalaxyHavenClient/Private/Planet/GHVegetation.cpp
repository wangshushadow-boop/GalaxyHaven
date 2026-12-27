#include "Planet/GHPlanetMesh.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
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
            TEXT("本机装饰草密度，0 关闭，1 最密。"));

        // 沿用地表的无光照顶点色材质。所有尺寸先在星心局部空间用米计算。
        struct FPlants
        {
            FDynamicMesh3 Mesh;
            const FVector Sun{.71, .26, .65};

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

            FLinearColor Light(FVector Up) const
            {
                const float Day = float(FMath::SmoothStep(-.38,.35,Up.Dot(Sun)));
                return FLinearColor(.10f,.17f,.28f) + FLinearColor(1.f,.96f,.84f)*Day;
            }

            // 两圈顶点共用一套拓扑。树干收尖，树冠的下缘、明暗和偏心由稳定编号决定。
            void Tree(const FTree& Item, const FEnvironment& Climate, uint32 Seed)
            {
                FRandomStream Random(int32(HashCombineFast(Seed, uint32(Item.Id))));
                const FVector Root = Item.RootM;
                const FVector Up = Root.GetSafeNormal();
                FVector U, V;
                Up.FindBestAxisVectors(U,V);
                U = U.RotateAngleAxis(Random.FRandRange(0.,360.),Up);
                const double H = Item.HeightM;
                const auto Lighting = Light(Up);
                const auto Layer = [&](FVector Base, double Height, double Radius, double Taper,
                    FLinearColor Tint, bool bCrown)
                {
                    constexpr int32 Sides = 7;
                    const FVector Top = Base + Up*Height;
                    const int32 Bottom = Vertex(Base,Lighting*Tint*.27f);
                    const int32 Peak = Vertex(Top,Lighting*Tint);
                    const int32 Start = Mesh.VertexCount();
                    for (int32 I = 0; I < Sides; ++I)
                    {
                        const FVector Radial = U.RotateAngleAxis(360.*I/Sides,Up);
                        const float Side = .58f + .32f * float(Sun.Dot(Radial));
                        const FVector Offset = Radial*Radius*(bCrown ? Random.FRandRange(.86,1.1) : 1.);
                        Vertex(Base + Offset + Up*(bCrown ? .18*Height : 0.),Lighting*Tint*(.65f*Side));
                        Vertex(Top + Offset*Taper - Up*(bCrown ? .34*Height : 0.),Lighting*Tint*(Side+.24f));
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
                Layer(Root-Up*.38,H*.62+.38,Item.RadiusM*1.12,.78,FColor(129,76,48),false);
                const bool bPine = Climate.TemperatureC < 10.;
                const float Wet = FMath::Clamp(float(Climate.Moisture)+Random.FRand()*.2f,0.f,1.f);
                const auto Leaf = FMath::Lerp(FLinearColor(FColor(189,151,56)),
                    FLinearColor(bPine ? FColor(32,111,98) : FColor(48,145,76)),Wet);
                if (bPine)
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

            // 一个候选只属于一个真实地表三角形。用重心定位，改动同块其他三角形时草丛不会跳位。
            void Grass(const FDynamicMesh3& Surface, const FHomeTerrain& Field, double Density)
            {
                if (Density <= 0.) return;
                const auto Seed = Field.DecorationSeed();
                const auto* Normals = Surface.Attributes()->PrimaryNormals();
                for (int32 I : Surface.TriangleIndicesItr())
                {
                    const FVector P = Surface.GetTriCentroid(I)*.01;
                    const FIntVector Key(FMath::RoundToInt(P.X*100.),FMath::RoundToInt(P.Y*100.),FMath::RoundToInt(P.Z*100.));
                    FRandomStream Random(int32(HashCombineFast(Seed,GetTypeHash(Key))));
                    // 按三角形实际面积控制每平方米草量，先做廉价筛选。
                    if (Random.FRand() >= Density*Surface.GetTriArea(I)*.00003) continue;
                    const FVector Up = P.GetSafeNormal();
                    const auto T = Surface.GetTriangle(I);
                    const auto Sum = Normals->GetElement(T.A) + Normals->GetElement(T.B) + Normals->GetElement(T.C);
                    const FVector N = FVector(Sum).GetSafeNormal();
                    if (Up.Dot(N) < .88 || Field.SurfaceMaterial(P,N) != Inventory::Soil ||
                        FMath::Abs(P.Size() - Field.Radius() - Field.SurfaceHeight(Up)) > .35 || Field.IsReserved(P)) continue;
                    const auto Env = Field.Environment(Up);
                    if (Env.River > .12 || Env.Lake > .12 || Env.TemperatureC < 0. ||
                        Random.FRand() > Env.Moisture * (1. + FMath::PerlinNoise3D(P*.16))) continue;

                    const auto Color = Light(Up)*FMath::Lerp(FLinearColor(FColor(223,181,87)),
                        FLinearColor(FColor(119,196,76)),float(Env.Moisture));
                    FVector U,V;
                    Up.FindBestAxisVectors(U,V);
                    const double Angle = Random.FRandRange(0.,360.);
                    for (int32 Blade = 0; Blade < 5; ++Blade)
                    {
                        const FVector Lean = U.RotateAngleAxis(Angle + Blade*72.,Up);
                        const FVector Side = Up.Cross(Lean)*.045;
                        const FVector Base = P-Up*.025;
                        const FVector Tip = P+Up*Random.FRandRange(.16,.36)+Lean*Random.FRandRange(.09,.23);
                        const int32 A = Vertex(Base+Side,Color*.32f);
                        Vertex(Tip,Color);
                        Vertex(Base-Side,Color*.32f);
                        Face(A,A+1,A+2);
                    }
                }
            }
        };

        // 树按邻近位置合批，草跟随各地表组件。显示网格不参与物理、寻路或生成摘要。
        struct FVegetation
        {
            using FVisual = TWeakObjectPtr<UDynamicMeshComponent>;
            struct FGrove
            {
                TArray<int32> Indices;
                FVisual Visual;
            };
            TWeakObjectPtr<AGHHomeScene> Scene;
            TSharedRef<const FHomeTerrain> Field;
            TStrongObjectPtr<UMaterialInterface> Material;
            TMap<FIntVector,FGrove> Groves;
            TBitArray<> Removed;
            TMap<FVisual,FVisual> GrassBySurface;

            FVegetation(AGHHomeScene& Owner, TSharedRef<const FHomeTerrain> Terrain, UMaterialInterface* Colors)
                : Scene(&Owner), Field(MoveTemp(Terrain)), Material(Colors)
            {
                const auto Trees = Field->Trees();
                for (int32 I = 0; I < Trees.Num(); ++I)
                {
                    const FVector P = Trees[I].RootM / (2.*FHomeTerrain::ChunkSize);
                    const FIntVector Key(FMath::FloorToInt(P.X),FMath::FloorToInt(P.Y),FMath::FloorToInt(P.Z));
                    Groves.FindOrAdd(Key).Indices.Add(I);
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
                    Visual = NewObject<UDynamicMeshComponent>(Scene.Get());
                    Visual->SetCanEverAffectNavigation(false);
                    Visual->SetGenerateOverlapEvents(false);
                    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Visual->SetCastShadow(false);
                    Visual->SetCullDistance(CullDistance);
                    Visual->SetWorldLocation(HomeCenter);
                    Visual->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
                    Visual->SetMaterial(0,Material.Get());
                    Ref = Visual;
                }
                Visual->SetMesh(MoveTemp(Mesh));
                if (!Visual->IsRegistered()) Visual->RegisterComponent();
            }

            void Sync()
            {
                for (auto It = GrassBySurface.CreateIterator(); It; ++It)
                {
                    if (It.Key().IsValid()) continue;
                    if (It.Value().IsValid()) It.Value()->DestroyComponent();
                    It.RemoveCurrent();
                }
                const auto Trees = Field->Trees();
                const bool bFirst = Removed.IsEmpty();
                if (bFirst) Removed.Init(false,Trees.Num());
                for (auto& Pair : Groves)
                {
                    auto& Grove = Pair.Value;
                    bool bDirty = bFirst;
                    for (int32 I : Grove.Indices)
                    {
                        const bool bCut = Field->TreeRemoved(Trees[I].Id);
                        bDirty |= Removed[I] != bCut;
                        Removed[I] = bCut;
                    }
                    if (!bDirty) continue;
                    FPlants Batch;
                    for (int32 I : Grove.Indices)
                        if (!Removed[I]) Batch.Tree(Trees[I],Field->Environment(Trees[I].RootM),Field->DecorationSeed());
                    Install(Grove.Visual,MoveTemp(Batch.Mesh),0.f);
                }
            }

            void UpdateGrass(UDynamicMeshComponent& Component, const FDynamicMesh3& Surface)
            {
                if (!Component.ComponentHasTag(TEXT("HomeSurface"))) return;
                FPlants Batch;
                Batch.Grass(Surface,*Field,FMath::Clamp(GrassDensity.GetValueOnGameThread(),0.f,1.f));
                Install(GrassBySurface.FindOrAdd(&Component),MoveTemp(Batch.Mesh),4100.f);
            }

            void RefreshGrass(IConsoleVariable*)
            {
                if (!Scene.IsValid()) return;
                TInlineComponentArray<UDynamicMeshComponent*> Components(Scene.Get());
                for (auto* Component : Components)
                    if (Component->ComponentHasTag(TEXT("HomeSurface")))
                        UpdateGrass(*Component,*Component->GetMesh());
            }
        };
    }

    void BindVegetation(AGHHomeScene& Scene, TSharedRef<const FHomeTerrain> Field, UMaterialInterface* Material)
    {
        // 场景持有显示批次。重返星球复用同一份订阅，首次绑定较晚时主动补齐。
        if (Scene.OnVegetationChanged.IsBound()) return;
        auto View = MakeShared<FVegetation>(Scene,MoveTemp(Field),Material);
        Scene.OnVegetationChanged.AddLambda([View] { View->Sync(); });
        Scene.OnSurfaceBuilt.AddLambda([View](UDynamicMeshComponent& Component, FDynamicMesh3& Mesh, FIntVector)
        {
            View->UpdateGrass(Component,Mesh);
        });
        GrassDensity->OnChangedDelegate().AddSP(View,&FVegetation::RefreshGrass);
        if (Scene.IsReady())
        {
            View->Sync();
            View->RefreshGrass(nullptr);
        }
    }
}
