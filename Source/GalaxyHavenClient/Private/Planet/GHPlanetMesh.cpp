#include "Planet/GHPlanetMesh.h"
#include "Planet/GHEnvironment.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHHomeScene.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Generators/SphereGenerator.h"

namespace GH::Planet
{
    using namespace UE::Geometry;

    UDynamicMeshComponent* MakeScenery(AGHHomeScene& Scene, UMaterialInterface* Material)
    {
        auto* Visual = NewObject<UDynamicMeshComponent>(&Scene, NAME_None, RF_Transient);
        Visual->SetCanEverAffectNavigation(false);
        Visual->SetGenerateOverlapEvents(false);
        Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Visual->SetDeferredCollisionUpdatesEnabled(true, false);
        Visual->SetCastShadow(false);
        Visual->SetWorldLocation(HomeCenter);
        Visual->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Visual->SetMaterial(0, Material);
        return Visual;
    }

    FVector4f ShadeSurface(FVector P, FVector Normal, const FHomeTerrain& Field, Inventory::EResource Material)
    {
        const FVector Up = P.GetSafeNormal();
        const double Height = P.Size() - Field.Radius();
        const double Slope = 1 - Up.Dot(Normal);
        const float Grain = FMath::PerlinNoise3D(P * .26) + .5f * FMath::PerlinNoise3D(P * .9);
        // 河床与湖盆只给表土染色，洞壁、落石和开采出的矿脉始终按材料着色。
        const auto Mix = [](FLinearColor A, FLinearColor B, double X, double Min, double Max)
        {
            return FMath::Lerp(A, B, float(FMath::SmoothStep(Min, Max, X)));
        };
        const auto Rock = Mix(FColor(79, 66, 60), FColor(184, 155, 120), Grain, -.6, .6);
        auto Color = Rock;
        if (Material == Inventory::Soil)
        {
            const auto Climate = Field.Environment(Up);
            const double Moisture = Climate.Moisture + Grain * .09;
            Color = Mix(FColor(205, 151, 87), FColor(165, 175, 80), Moisture, .14, .43);
            Color = Mix(Color, FColor(53, 122, 77), Moisture, .38, .80);
            Color = Mix(Color, FColor(230, 241, 239), -Climate.TemperatureC, -2., 5.);
            const double Bed = FMath::Max(Climate.River, Climate.Lake);
            Color = Mix(Color, FColor(204, 189, 135), Bed, .04, .32);
            Color = Mix(Color, FColor(42, 133, 131), Bed, .22, .73);
            Color = Mix(Color, FColor(28, 79, 116), Climate.Lake, .59, 1.);
            Color = Mix(Color, Rock, Slope, .14, .43);
        }
        if (Material == Inventory::IronOre)
            Color = Mix(FColor(66,82,115), FColor(193,227,251), Grain, -.5, .5);
        else if (Material == Inventory::CopperOre)
            Color = Mix(FColor(150,58,29), FColor(255,166,76), Grain, -.5, .5);
        const FVector Light(.71, .26, .65);
        const double Day = FMath::SmoothStep(-.38, .35, Up.Dot(Light));
        const float Sun = float(Day * FMath::Max(0.0, Normal.Dot(Light)));
        const float Occlusion = float(.5 + .5 * FMath::SmoothStep(-15.0, -5.0, Height));
        Color *= (FLinearColor(.10f, .17f, .28f) + FLinearColor(1.f, .96f, .84f) * Sun)
                 * (Occlusion * (1.f + .24f * Grain));
        return FVector4f(Color.R, Color.G, Color.B, 1);
    }

    void ColorSurface(FDynamicMesh3& Mesh, FIntVector Origin, const FHomeTerrain& Field, bool bGround)
    {
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const auto* Normals = Mesh.Attributes()->PrimaryNormals();
        for (int32 I : Mesh.VertexIndicesItr())
        {
            const FVector P = Mesh.GetVertex(I) * .01 + FVector(Origin);
            const FVector Normal(Normals->GetElement(I));
            const auto Material = bGround ? Field.SurfaceMaterial(P, Normal) : Inventory::ResourceCount;
            Colors->AppendElement(ShadeSurface(P, Normal, Field, Material));
        }
        for (int32 I : Mesh.TriangleIndicesItr()) Colors->SetTriangle(I, Mesh.GetTriangle(I));
    }

    FDynamicMesh3 BuildSky()
    {
        // 远景星空跟随镜头位置，方向固定在世界坐标，转动时能感知方位变化。
        FSphereGenerator Dome;
        Dome.NumPhi = 60;
        Dome.NumTheta = 120;
        Dome.Radius = 500000;
        Dome.bReverseOrientation = true;
        Dome.Generate();
        FDynamicMesh3 Sky(&Dome);
        Sky.Attributes()->EnablePrimaryColors();
        auto* Colors = Sky.Attributes()->PrimaryColors();
        for (int32 I : Sky.VertexIndicesItr())
        {
            const FVector N = Sky.GetVertex(I) / Dome.Radius;
            const float Dust = FMath::PerlinNoise3D(N * 6) + .5f * FMath::PerlinNoise3D(N * 17);
            const float Band = FMath::Exp(-40.f * FMath::Square(float(N.Z + .32 * N.Y + .17) + .1f * Dust));
            Colors->AppendElement(FVector4f(.004f, .008f, .022f, 1) +
                FVector4f(.014f, .028f, .056f, 0) * (Band * (.65f + Dust)));
        }
        FRandomStream Random(2026);
        for (int32 I = 0; I < 6200; ++I)
        {
            const FVector N = Random.VRand();
            FVector U, V;
            N.FindBestAxisVectors(U, V);
            const double Radius = 390 + 440 * FMath::Pow(Random.FRand(), 5.f);
            U *= Radius;
            V = N.Cross(U);
            const FVector Center = N * (Dome.Radius * .98);
            const float Glow = Random.FRandRange(.16f, 1.f);
            const int32 A = Sky.AppendVertex(Center);
            Colors->AppendElement(FVector4f(.82f * Glow, .91f * Glow, Glow, 1));
            for (const auto& Delta : {U, V, -U, -V})
            {
                Sky.AppendVertex(Center + Delta);
                Colors->AppendElement(FVector4f(.004f, .008f, .022f, 1));
            }
            for (int32 J = 0; J < 4; ++J) Sky.AppendTriangle(A, A + 1 + J, A + 1 + (J + 1) % 4);
        }
        for (int32 I : Sky.TriangleIndicesItr()) Colors->SetTriangle(I, Sky.GetTriangle(I));
        return Sky;
    }
}
