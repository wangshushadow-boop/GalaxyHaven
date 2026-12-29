#include "Planet/GHHomeGeometry.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeScene.h"
#include "Algo/Unique.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Async/ParallelFor.h"
#include "Generators/MarchingCubes.h"
#include "Misc/Crc.h"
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
        Surface->SetWorldLocation(FrameFor(Owner.GetWorld()).CenterCm);
        Surface->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Surface->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Surface->SetCollisionResponseToAllChannels(ECR_Block);
        Surface->bUseAsyncCooking = false;
        Surface->SetComplexAsSimpleCollisionEnabled(true, false);
        return Surface;
    }

    static EChunkResult BuildSurface(FDynamicMesh3& Mesh, int32 N, FIntVector Base, FIntVector Origin,
        TFunctionRef<double(FIntVector)> Density)
    {
        constexpr int32 Border = FHomeTerrain::ChunkHalo;
        const int32 Stride = N + 1 + 2 * Border;
        // 在块外多采样一层，使共享边的插值位置和法线两侧一致。
        TArray<float> Samples;
        Samples.SetNumUninitialized(Stride * Stride * Stride);
        const auto At = [&](FIntVector I) -> float&
        {
            return Samples[(I.X+Border) + Stride * ((I.Y+Border) + Stride * (I.Z+Border))];
        };
        bool bSolid = false, bAir = false;
        for (int32 Z = -Border; Z <= N + Border; ++Z)
        for (int32 Y = -Border; Y <= N + Border; ++Y)
        for (int32 X = -Border; X <= N + Border; ++X)
        {
            const FIntVector I(X,Y,Z);
            const float Value = float(Density(Base + I));
            if (!FMath::IsFinite(Value)) return EChunkResult::Failed;
            At(I) = Value;
            // 只有块内单元的角点参与提面。外层异号只影响法线。
            if (I.GetMin() < 0 || I.GetMax() > N) continue;
            bSolid |= Value < 0;
            bAir |= Value >= 0;
        }
        if (!bSolid || !bAir) return EChunkResult::Empty;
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
        if (Cubes.Triangles.IsEmpty()) return EChunkResult::Empty;
        const bool bComplete = Mesh.Copy(&Cubes);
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
        // 复制时 UE 可能跳过无效三角形。残缺的网格不能替换地形碰撞。
        return bComplete ? EChunkResult::Surface : EChunkResult::Failed;
    }

    static uint32 ChunkHash(const FChunkMesh& Chunk)
    {
        uint32 CRC = 0;
        CRC = FCrc::MemCrc32(&Chunk.Key, sizeof(Chunk.Key), CRC);
        CRC = FCrc::MemCrc32(&Chunk.Result, sizeof(Chunk.Result), CRC);
        for (int32 Index : Chunk.Mesh.VertexIndicesItr())
        {
            const FVector V = Chunk.Mesh.GetVertex(Index) * 10.;
            const FIntVector Millimeters(FMath::RoundToInt(V.X), FMath::RoundToInt(V.Y), FMath::RoundToInt(V.Z));
            CRC = FCrc::MemCrc32(&Millimeters, sizeof(Millimeters), CRC);
        }
        for (int32 Index : Chunk.Mesh.TriangleIndicesItr())
        {
            const auto Triangle = Chunk.Mesh.GetTriangle(Index);
            CRC = FCrc::MemCrc32(&Triangle, sizeof(Triangle), CRC);
        }
        return CRC;
    }

    TArray<FChunkKey> ViewChunks(FVector CenterM, double RadiusM)
    {
        FChunkDemand View;
        if (!View.RequireSphere(CenterM, RadiusM)) return {};
        TArray<FChunkKey> Result;
        const auto Ordered = View.Ordered();
        Result.Reserve(Ordered.Num());
        for (const auto& Request : Ordered) Result.Add(Request.Key);
        return Result;
    }

    FChunkMesh BuildChunk(const FHomeTerrain& Terrain, FChunkKey Key, const TMap<FIntVector, float>* Pending)
    {
        FChunkMesh Chunk;
        Chunk.Key = Key;
        const auto Samples = FChunkSamples::ForKey(Key);
        if (!Samples) return Chunk;
        if (!Pending && !Terrain.MayHaveSurface(*Samples))
        {
            Chunk.Result = EChunkResult::Empty;
            Chunk.SurfaceHash = ChunkHash(Chunk);
            return Chunk;
        }
        const FIntVector Base = Samples->Min + FIntVector(FHomeTerrain::ChunkHalo);
        Chunk.Result = BuildSurface(Chunk.Mesh, FHomeTerrain::ChunkSize, Base, FIntVector(0), [&](FIntVector P)
        {
            if (const float* Value = Pending ? Pending->Find(P) : nullptr) return double(*Value);
            return Terrain.Density(P);
        });
        if (Chunk.Result == EChunkResult::Failed) Chunk.Mesh.Clear();
        else Chunk.SurfaceHash = ChunkHash(Chunk);
        return Chunk;
    }

    TArray<FChunkMesh> BuildChunks(const FHomeTerrain& Terrain, TArray<FChunkKey> Keys,
        const TMap<FIntVector, float>* Pending)
    {
        Keys.Sort(ChunkKeyLess);
        Keys.SetNum(Algo::Unique(Keys), EAllowShrinking::No);
        TArray<FChunkMesh> Result;
        Result.SetNum(Keys.Num());
        ParallelFor(Keys.Num(), [&](int32 I)
        {
            Result[I] = BuildChunk(Terrain, Keys[I], Pending);
        });
        return Result;
    }

    bool ChunksComplete(TConstArrayView<FChunkMesh> Built)
    {
        for (const auto& Chunk : Built)
            if (Chunk.Result == EChunkResult::Failed) return false;
        return true;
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
