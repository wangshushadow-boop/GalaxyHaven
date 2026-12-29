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
        Visual->SetWorldLocation(FrameFor(Scene.GetWorld()).CenterCm);
        Visual->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Visual->SetMaterial(0, Material);
        return Visual;
    }

    FVector4f ShadeSurface(FVector P, FVector Normal, const FHomeTerrain& Field, Inventory::EResource Material)
    {
        const FVector Up = P.GetSafeNormal();
        const double Height = P.Size() - Field.Radius();
        const double Slope = 1. - FMath::Max(0., Up.Dot(Normal));
        // 在星心局部空间采样，块边与远景外壳共享色带。明暗交给场景光源。
        const float Grain = FMath::PerlinNoise3D(P * .26) + .5f * FMath::PerlinNoise3D(P * .9);
        const auto Mix = [](FLinearColor A, FLinearColor B, double X, double Min, double Max)
        {
            return FMath::Lerp(A, B, float(FMath::SmoothStep(Min, Max, X)));
        };
        const auto Rock = Mix(FColor(79, 66, 60), FColor(184, 155, 120), Grain, -.6, .6);
        auto Color = Rock;
        double TextureWeight = 1.;
        if (Material == Inventory::Soil || Material == Inventory::Stone)
        {
            FEnvironment Climate;
            const double Surface = Field.SurfaceHeight(Up, &Climate);
            const double Skin = (1. - FMath::SmoothStep(.35, 1.25, FMath::Abs(Height - Surface))) *
                FMath::SmoothStep(.05, .65, Up.Dot(Normal));
            if (Material == Inventory::Soil)
            {
                const double Moisture = Climate.Moisture + Grain * .09;
                const double Depth = FMath::SmoothStep(.05, 1.1, Climate.SoilDepthM);
                const double Gentle = 1. - FMath::SmoothStep(.08, .45, Slope);
                const double Cover = Skin * Depth * Gentle;
                const auto Earth = Mix(FColor(196, 141, 86), FColor(109, 76, 54), Moisture, .12, .95);
                auto Turf = Mix(FColor(192, 166, 87), FColor(64, 127, 75), Moisture, .24, .84);
                Turf = Mix(Turf, FColor(227, 237, 239), -Climate.TemperatureC, -2., 5.);
                Color = FMath::Lerp(Earth, Turf, float(Cover));
                const double Exposed = Skin * (1. - Depth * Gentle);
                Color = FMath::Lerp(Color, Rock, float(Exposed));
                TextureWeight = .15 + .85 * Exposed;
            }
            // 水面单独裁切。不能蓄水的断面留下湿泥和砾石，洞壁和矿带不染水色。
            if (Skin > 0.)
            {
                const double Bed = FMath::Max(Climate.River, Climate.Lake);
                const double Wet = Skin * FMath::Max(Climate.Bank * .65, FMath::SmoothStep(0., .45, Bed));
                const auto Silt = Mix(FColor(166, 143, 99), FColor(68, 71, 56), Bed, .0, .75);
                Color = FMath::Lerp(Color, Silt, float(Wet));
                TextureWeight = FMath::Max(TextureWeight, Wet);
            }
        }
        if (Material == Inventory::IronOre)
            Color = Mix(FColor(66,82,115), FColor(193,227,251), Grain, -.5, .5);
        else if (Material == Inventory::CopperOre)
            Color = Mix(FColor(150,58,29), FColor(255,166,76), Grain, -.5, .5);
        return FVector4f(Color.R, Color.G, Color.B, float(TextureWeight));
    }

    void ColorSurface(FDynamicMesh3& Mesh, FIntVector Origin, const FHomeTerrain& Field, bool bGround)
    {
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const auto* Normals = Mesh.Attributes()->PrimaryNormals();
        for (int32 I : Mesh.VertexIndicesItr())
        {
            // 残块颜色在初始岩层坐标中烘入顶点，随后跟随刚体移动。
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
