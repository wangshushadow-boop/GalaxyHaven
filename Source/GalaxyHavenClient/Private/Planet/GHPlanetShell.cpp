#include "Planet/GHPlanetShell.h"
#include "Planet/GHPlanetMesh.h"
#include "Async/ParallelFor.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

namespace GH::Planet
{
    using namespace UE::Geometry;

    // 只在粗面明显切平山脊或跨过河谷时补一个地表点。保留三条共边，邻面无需同步细分。
    static void SampleShell(const FHomeTerrain& Field, TArray<FVector>& Points, TArray<FIntVector>& Faces)
    {
        TArray<FIntVector> Coarse;
        Field.SampleSurfaceGrid(Points, Coarse);
        Faces.Reserve(Coarse.Num());
        for (const auto& F : Coarse)
        {
            const FVector Center = (Points[F.X] + Points[F.Y] + Points[F.Z]) / 3.;
            const FVector Up = Center.GetSafeNormal();
            const double Radius = Field.Radius() + Field.SurfaceHeight(Up);
            // 半个近景格点以内的高差留给近景网格。
            if (FMath::Abs(Radius - Center.Size()) <= .5)
            {
                Faces.Add(F);
                continue;
            }
            const int32 Mid = Points.Add(Up * Radius);
            Faces.Emplace(F.X, F.Y, Mid);
            Faces.Emplace(F.Y, F.Z, Mid);
            Faces.Emplace(F.Z, F.X, Mid);
        }
    }

    FPlanetShell::FPlanetShell(const FHomeTerrain& Field, TSet<FChunkKey> Installed)
        : Covered(MoveTemp(Installed))
    {
        SampleShell(Field, Points, Faces);
        // 球网细分时同一父面的子面连续存放。每批只需更新与进出区块相交的部分。
        PatchSize = FMath::Clamp(Faces.Num() / 80, 256, 1024);
        Normals.Init(FVector3f::ZeroVector, Points.Num());
        Missing.SetNumZeroed(Faces.Num());
        for (int32 I = 0; I < Faces.Num(); ++I)
        {
            auto& F = Faces[I];
            const FVector A = Points[F.X], B = Points[F.Y], C = Points[F.Z];
            // UE 外表面使用顺时针绕序。跨批次共享同一顶点法线和色值。
            FVector N = (C - A).Cross(B - A);
            if (N.Dot(A) < 0.)
            {
                Swap(F.Y, F.Z);
                N = -N;
            }
            Normals[F.X] += FVector3f(N);
            Normals[F.Y] += FVector3f(N);
            Normals[F.Z] += FVector3f(N);

            // 整面外扩一段重叠带，避免用面心或单个角点判断时切开跨块山脊。
            constexpr double OverlapM = 1.5;
            const auto Range = FChunkBox::Query(FBox(ForceInit) + A + B + C, OverlapM);
            if (!Range)
            {
                Missing[I] = 1;
                continue;
            }
            Range->Visit([&](FChunkKey Key)
            {
                FacesByKey.FindOrAdd(Key).Add(I);
                if (!Covered.Contains(Key)) ++Missing[I];
            });
        }
        Colors.SetNumUninitialized(Points.Num());
        ParallelFor(Points.Num(), [&](int32 I)
        {
            auto& P = Points[I];
            Normals[I].Normalize();
            const FVector Normal(Normals[I]);
            // 材料探针在回缩之前读取天然实体，和近景共用同一套坡度及土层过渡。
            Colors[I] = ShadeSurface(P, Normal, Field, Field.SurfaceMaterial(P, Normal));
            // 粗面略低于近景，平坦台地的重叠部分由真实地表遮住。
            P = P * 100. - P.GetSafeNormal() * 25.;
        });
        const int32 Count = FMath::DivideAndRoundUp(Faces.Num(), PatchSize);
        Initial.Reserve(Count);
        for (int32 I = 0; I < Count; ++I) Initial.Add(BuildPatch(I));
    }

    void FPlanetShell::SetCovered(FChunkKey Key, bool bCovered)
    {
        if (Covered.Contains(Key) == bCovered) return;
        if (bCovered) Covered.Add(Key);
        else Covered.Remove(Key);
        const auto* Affected = FacesByKey.Find(Key);
        if (!Affected) return;
        for (const int32 I : *Affected)
        {
            const bool bVisible = Missing[I] > 0;
            Missing[I] += bCovered ? -1 : 1;
            if (bVisible != (Missing[I] > 0)) Dirty.Add(I / PatchSize);
        }
    }

    bool FPlanetShell::NeedsCover(FChunkKey Key) const
    {
        if (Covered.Contains(Key) || (Initial.IsEmpty() && Dirty.IsEmpty())) return false;
        const auto* Affected = FacesByKey.Find(Key);
        if (!Affected) return false;
        for (const int32 Face : *Affected)
        {
            const int32 Index = Face / PatchSize;
            if (Index < Initial.Num() || Dirty.Contains(Index)) return true;
        }
        return false;
    }

    FDynamicMesh3 FPlanetShell::BuildPatch(int32 Index) const
    {
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Paint = Mesh.Attributes()->PrimaryColors();
        auto* Shading = Mesh.Attributes()->PrimaryNormals();
        TMap<int32, int32> Vertices;
        const auto Vertex = [&](int32 Id)
        {
            if (const int32* Found = Vertices.Find(Id)) return *Found;
            const int32 V = Mesh.AppendVertex(Points[Id]);
            Vertices.Add(Id, V);
            Paint->AppendElement(Colors[Id]);
            Shading->AppendElement(Normals[Id]);
            return V;
        };
        const int32 End = FMath::Min((Index + 1) * PatchSize, Faces.Num());
        for (int32 I = Index * PatchSize; I < End; ++I)
        {
            if (!Missing[I]) continue;
            const auto& F = Faces[I];
            const FIndex3i T{Vertex(F.X), Vertex(F.Y), Vertex(F.Z)};
            const int32 Face = Mesh.AppendTriangle(T);
            Paint->SetTriangle(Face, T);
            Shading->SetTriangle(Face, T);
        }
        return Mesh;
    }

    void FPlanetShell::Flush(AGHHomeScene& Scene, UMaterialInterface* Material)
    {
        if (Initial.IsEmpty() && Dirty.IsEmpty()) return;
        // 首批已在后台完成。构网期间有进出时，只重做受影响的批次。
        const auto Install = [&](int32 Index, FDynamicMesh3&& Mesh)
        {
            auto& Ref = Visuals[Index];
            auto* Visual = Ref.Get();
            if (!Mesh.TriangleCount())
            {
                if (Visual) Visual->DestroyComponent();
                Ref.Reset();
                return true;
            }
            if (!Visual)
            {
                Visual = MakeScenery(Scene, Material);
                Visual->ComponentTags.Add(TEXT("PlanetShell"));
                Ref = Visual;
            }
            Visual->SetMesh(MoveTemp(Mesh));
            if (!Visual->IsRegistered()) Visual->RegisterComponent();
            // 只有实际注册的批次才能接手近景。失败时保留旧面，下一帧重建该批次。
            if (Visual->IsRegistered()) return true;
            Visual->DestroyComponent();
            Ref.Reset();
            Dirty.Add(Index);
            return false;
        };
        // 客户端组件每帧只提交一次。首次安装和增量共用限额，单个网格提交不可中断。
        if (Visuals.IsEmpty()) Visuals.SetNum(Initial.Num());
        constexpr int32 PatchesPerFrame = 8;
        const double Deadline = FPlatformTime::Seconds() + .002;
        for (int32 N = 0; N < PatchesPerFrame; ++N)
        {
            if (!Initial.IsEmpty())
            {
                const int32 I = Initial.Num() - 1;
                if (Dirty.Remove(I)) Initial[I] = BuildPatch(I);
                if (!Install(I, MoveTemp(Initial[I]))) break;
                Initial.RemoveAt(I, 1, EAllowShrinking::No);
            }
            else if (!Dirty.IsEmpty())
            {
                // 从上次提交的位置继续轮转，避免反复进出的区域挤掉其他更新。
                while (!Dirty.Remove(NextDirty)) NextDirty = (NextDirty + 1) % Visuals.Num();
                if (!Install(NextDirty, BuildPatch(NextDirty))) break;
                NextDirty = (NextDirty + 1) % Visuals.Num();
            }
            else break;
            if (FPlatformTime::Seconds() >= Deadline) break;
        }
    }
}
