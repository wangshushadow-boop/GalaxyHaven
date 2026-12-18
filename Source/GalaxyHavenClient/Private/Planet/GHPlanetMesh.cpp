#include "Planet/GHPlanetMesh.h"
#include "Planet/GHHomeTerrain.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Generators/SphereGenerator.h"

namespace GH::Planet
{
    using namespace UE::Geometry;

    static FVector4f Shade(FVector P, FVector Normal, double Radius, Inventory::EResource Material)
    {
        const FVector Up = P.GetSafeNormal();
        const double Height = P.Size() - Radius;
        const double Slope = 1 - Up.Dot(Normal);
        const float Grain = FMath::PerlinNoise3D(P * .26) + .5f * FMath::PerlinNoise3D(P * .9);
        const double H = Height + Grain * .65;
        // 按高度和坡度混合谷地、草甸、裸岩与雪线，背光侧保留冷色环境光。
        const auto Mix = [](FLinearColor A, FLinearColor B, double X, double Min, double Max)
        {
            return FMath::Lerp(A, B, float(FMath::SmoothStep(Min, Max, X)));
        };
        auto Color = Mix(FColor(14, 61, 109), FColor(26, 157, 154), H, -6.2, -2.7);
        Color = Mix(Color, FColor(214, 195, 138), H, -2.7, -1.75);
        Color = Mix(Color, FColor(55, 126, 78), H, -1.85, -.55);
        Color = Mix(Color, FColor(153, 173, 82), H, -.4, 3.5);
        const auto Rock = Mix(FColor(79, 66, 60), FColor(184, 155, 120), Grain, -.6, .6);
        Color = Mix(Color, Rock, H + Slope * 9, 3.5, 7);
        Color = Mix(Color, Rock, Slope, .17, .48);
        Color = Mix(Color, FColor(234, 247, 255), H - Slope * 5, 8, 11);
        Color = Mix(Color, Rock, -Height, 7, 11);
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
            Colors->AppendElement(Shade(P, Normal, Field.Radius(), Material));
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
