#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Async/ParallelFor.h"
#include "Generators/MarchingCubes.h"
#include "PhysicsEngine/AggregateGeom.h"

namespace GH::Planet
{
    using namespace UE::Geometry;

    // 候选筛选和正式场景共用同一份碰撞配置，当帧即可查询。
    UDynamicMeshComponent* NewHomeSurface(AActor& Owner)
    {
        auto* Surface = NewObject<UDynamicMeshComponent>(&Owner, NAME_None, RF_Transient);
        Surface->ComponentTags.Add(TEXT("HomeSurface"));
        Surface->SetMobility(EComponentMobility::Static);
        Surface->SetCollisionObjectType(ECC_WorldStatic);
        Surface->SetWorldLocation(HomeCenter);
        Surface->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Surface->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Surface->SetCollisionResponseToAllChannels(ECR_Block);
        Surface->bUseAsyncCooking = false;
        Surface->SetComplexAsSimpleCollisionEnabled(true, false);
        return Surface;
    }

    static void BuildSurface(FDynamicMesh3& Mesh, int32 N, FIntVector Base, FIntVector Origin,
        TFunctionRef<double(FIntVector)> Density)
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
        auto* Normals = Mesh.Attributes()->PrimaryNormals();
        for (int32 I : Mesh.VertexIndicesItr())
        {
            const FVector V = Mesh.GetVertex(I);
            const FIntVector Lo(V);
            const FIntVector Hi(FMath::CeilToInt(V.X), FMath::CeilToInt(V.Y), FMath::CeilToInt(V.Z));
            const FVector P = V + FVector(Base);
            const FVector Normal = FMath::Lerp(Gradient(Lo), Gradient(Hi), (V - FVector(Lo)).Size()).GetSafeNormal();
            Normals->AppendElement(FVector3f(Normal));
            Mesh.SetVertex(I, (P - FVector(Origin)) * 100.0);
        }
        for (int32 I : Mesh.TriangleIndicesItr())
        {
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
            BuildSurface(Result[I].Mesh, N, Keys[I] * N, FIntVector(0),
                [&](FIntVector P) { return Terrain.Density(P); });
        });
        return Result;
    }

    void BuildRock(const FFallenRock& Rock, FDynamicMesh3& Mesh, FKAggregateGeom& Collision)
    {
        const TSet<FIntVector> Cells(Rock.Cells);
        BuildSurface(Mesh, FFallenRock::Side + 1, Rock.Origin - FIntVector(1), Rock.Origin,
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

}
