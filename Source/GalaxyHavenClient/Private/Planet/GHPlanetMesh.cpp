#include "Planet/GHPlanetMesh.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Async/ParallelFor.h"
#include "Generators/MarchingCubes.h"
#include "Generators/SphereGenerator.h"
#include "PhysicsEngine/AggregateGeom.h"

namespace GH::Planet
{
    using namespace UE::Geometry;

    static FVector4f Shade(FVector P, FVector Normal, double Radius)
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
        const FVector Light(.71, .26, .65);
        const double Day = FMath::SmoothStep(-.38, .35, Up.Dot(Light));
        const float Sun = float(Day * FMath::Max(0.0, Normal.Dot(Light)));
        const float Occlusion = float(.5 + .5 * FMath::SmoothStep(-15.0, -5.0, Height));
        Color *= (FLinearColor(.10f, .17f, .28f) + FLinearColor(1.f, .96f, .84f) * Sun)
                 * (Occlusion * (1.f + .24f * Grain));
        return FVector4f(Color.R, Color.G, Color.B, 1);
    }

    static void BuildSurface(FDynamicMesh3& Mesh, int32 N, FIntVector Base, FIntVector Origin,
        double Radius, TFunctionRef<double(FIntVector)> Density)
    {
        const int32 Stride = N + 3;
        // 在块外多采样一层，使共享边的插值位置和法线两侧一致。
        TArray<float> Samples;
        Samples.SetNumUninitialized(Stride * Stride * Stride);
        const auto At = [&](FIntVector I) -> float&
        {
            return Samples[(I.X+1) + Stride * ((I.Y+1) + Stride * (I.Z+1))];
        };
        bool bSolid = false, bAir = false;
        for (int32 Z = -1; Z <= N + 1; ++Z)
        for (int32 Y = -1; Y <= N + 1; ++Y)
        for (int32 X = -1; X <= N + 1; ++X)
        {
            const FIntVector I(X,Y,Z);
            const float Value = float(Density(Base + I));
            At(I) = Value;
            bSolid |= Value < 0;
            bAir |= Value >= 0;
        }
        if (!bSolid || !bAir) return;
        const auto Gradient = [&](FIntVector I)
        {
            return FVector(At(I + FIntVector(1,0,0)) - At(I - FIntVector(1,0,0)),
                           At(I + FIntVector(0,1,0)) - At(I - FIntVector(0,1,0)),
                           At(I + FIntVector(0,0,1)) - At(I - FIntVector(0,0,1)));
        };
        FMarchingCubes Cubes;
        Cubes.CubeSize = 1;
        // UE 会在每个轴的 bounds 尺寸上加一个单元。
        Cubes.Bounds = FAxisAlignedBox3d(FVector::ZeroVector, FVector(N - 1));
        Cubes.bParallelCompute = false;
        Cubes.bEnableValueCaching = false;
        Cubes.Implicit = [&](FVector P) { return double(At(FIntVector(P))); };
        // 负密度在内部，调整三角形绕序，使外表面朝外、洞壁朝向空气。
        Cubes.bReverseOrientation = true;
        Cubes.Generate();
        if (Cubes.Triangles.IsEmpty()) return;
        Mesh.Copy(&Cubes);
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        auto* Normals = Mesh.Attributes()->PrimaryNormals();
        for (int32 I : Mesh.VertexIndicesItr())
        {
            const FVector V = Mesh.GetVertex(I);
            const FIntVector Lo(V);
            const FIntVector Hi(FMath::CeilToInt(V.X), FMath::CeilToInt(V.Y), FMath::CeilToInt(V.Z));
            const FVector P = V + FVector(Base);
            const FVector Normal = FMath::Lerp(Gradient(Lo), Gradient(Hi), (V - FVector(Lo)).Size()).GetSafeNormal();
            Normals->AppendElement(FVector3f(Normal));
            Colors->AppendElement(Shade(P, Normal, Radius));
            Mesh.SetVertex(I, (P - FVector(Origin)) * 100.0);
        }
        for (int32 I : Mesh.TriangleIndicesItr())
        {
            Colors->SetTriangle(I, Mesh.GetTriangle(I));
            Normals->SetTriangle(I, Mesh.GetTriangle(I));
        }
    }

    TArray<FChunkMesh> BuildChunks(const FHomeTerrain& Terrain, const TArray<FIntVector>& Keys)
    {
        TArray<FChunkMesh> Result;
        Result.SetNum(Keys.Num());
        ParallelFor(Keys.Num(), [&](int32 I)
        {
            Result[I].Key = Keys[I];
            constexpr int32 N = FHomeTerrain::ChunkSize;
            BuildSurface(Result[I].Mesh, N, Keys[I] * N, FIntVector(0), Terrain.Radius(),
                [&](FIntVector P) { return Terrain.Density(P); });
        });
        return Result;
    }

    void BuildRock(const FFallenRock& Rock, double Radius, FDynamicMesh3& Mesh, FKAggregateGeom& Collision)
    {
        const TSet<FIntVector> Cells(Rock.Cells);
        BuildSurface(Mesh, FFallenRock::Side + 1, Rock.Origin - FIntVector(1), Rock.Origin, Radius,
            [&](FIntVector P) { return Cells.Contains(P) ? -.5 : .5; });

        // 动态物体使用复合简单碰撞。合并每行连续岩石，保留凹处并在断口留出接触间隙。
        const FIntVector Step(1,0,0);
        for (const auto& P : Rock.Cells)
        {
            if (Cells.Contains(P - Step)) continue;
            int32 Length = 1;
            while (Cells.Contains(P + Step * Length)) ++Length;
            auto& Box = Collision.BoxElems.AddDefaulted_GetRef();
            Box.Center = FVector(P - Rock.Origin) * 100 + FVector((Length - 1) * 50, 0, 0);
            Box.X = 100 * Length - 6;
            Box.Y = Box.Z = 94;
        }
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
