#include "Planet/GHOrbitDetail.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetMesh.h"
#include "Async/Async.h"
#include "Components/DynamicMeshComponent.h"

namespace GH::Planet
{
    void FOrbitDetail::Discard(FChunkKey Key)
    {
        if (Request && *Request == Key) Request.Reset();
        if (const auto* Visual = Visuals.Find(Key))
        {
            Retired.Add(Key, *Visual);
            Visuals.Remove(Key);
        }
        if (Covered.Remove(Key)) Changed.Add(Key);
    }

    void FOrbitDetail::Invalidate(TConstArrayView<FChunkKey> Keys)
    {
        // 只撤销受影响的结果。其它区域的在途任务可继续使用旧快照。
        Snapshot.Reset();
        for (const auto Key : Keys) Discard(Key);
        Wanted.Reset();
    }

    void FOrbitDetail::Focus(const FHomeTerrain& Field, const TOptional<FVector>& EyeM)
    {
        // 近看矿洞的默认高度为 44 米。高度和覆盖范围都留出退场余量。
        constexpr double EnterM = 54., ExitM = 72., DetailM = 36., KeepM = 48.;
        TOptional<FVector> Next;
        if (EyeM && !EyeM->ContainsNaN())
        {
            const FVector Up = EyeM->GetSafeNormal();
            const double Surface = Field.Radius() + Field.SurfaceHeight(Up);
            if (!Up.IsZero() && EyeM->Size() - Surface <= (CenterM ? ExitM : EnterM))
                Next = Up * Surface;
        }
        if (!Next)
        {
            if (!CenterM) return;
            CenterM.Reset();
            Request.Reset();
            Snapshot.Reset();
            Wanted.Reset();
            for (const auto Key : Covered.Array()) Discard(Key);
            return;
        }
        if (CenterM && !Wanted.IsEmpty() && FVector::DistSquared(*CenterM, *Next) < FMath::Square(3.)) return;
        CenterM = Next;
        Wanted = ViewChunks(*CenterM, DetailM);
        const auto Priority = [&](FChunkKey Key)
        {
            const auto Box = FHomeTerrain::ChunkBounds(FVector::ZeroVector, Key);
            if (Box.ComputeSquaredDistanceToPoint(Field.Landmarks().Mouth * 100.) <= FMath::Square(1200.)) return 0;
            return Field.IsEdited(Key) ? 1 : 2;
        };
        // 同级沿用由近到远的顺序，尽快让真实洞壁替换洞口处的粗地表。
        Wanted.StableSort([&](FChunkKey A, FChunkKey B) { return Priority(A) < Priority(B); });
        for (const auto Key : Covered.Array())
        {
            const auto Box = FHomeTerrain::ChunkBounds(FVector::ZeroVector, Key);
            if (Box.ComputeSquaredDistanceToPoint(*CenterM * 100.) > FMath::Square(KeepM * 100.)) Discard(Key);
        }
        if (Request && !Wanted.Contains(*Request)) Request.Reset();
    }

    bool FOrbitDetail::Install(AGHHomeScene& Scene, UMaterialInterface* Material, FChunkMesh&& Chunk)
    {
        if (Chunk.Result != EChunkResult::Surface) return Chunk.Result == EChunkResult::Empty;
        auto* Visual = MakeScenery(Scene, Material);
        Visual->ComponentTags.Add(TEXT("PlanetOrbitDetail"));
        Visual->SetMesh(MoveTemp(Chunk.Mesh));
        Visual->RegisterComponent();
        if (!Visual->IsRegistered())
        {
            Visual->DestroyComponent();
            return false;
        }
        Visuals.Add(Chunk.Key, Visual);
        return true;
    }

    void FOrbitDetail::Update(AGHHomeScene& Scene, const FHomeTerrain& Field, UMaterialInterface* Material,
        const TSet<FChunkKey>& Installed, const TOptional<FVector>& EyeCm)
    {
        Focus(Field, EyeCm ? TOptional<FVector>(FrameFor(Scene.GetWorld()).ToLocal(*EyeCm)) : TOptional<FVector>{});
        if (Work.IsValid())
        {
            if (!Work.IsReady()) return;
            auto Chunk = Work.Consume();
            const auto Key = Chunk.Key;
            const bool bCurrent = Request && *Request == Key && !Installed.Contains(Key);
            Request.Reset();
            if (bCurrent)
            {
                if (Install(Scene, Material, MoveTemp(Chunk)))
                {
                    Covered.Add(Key);
                    Changed.Add(Key);
                }
                else Wanted.Remove(Key); // 失败时保留粗地表，镜头移动或编辑后重新选取。
            }
        }

        // 一次只提交一个后台请求。快速转镜时等旧任务返回，避免堆积废弃工作。
        for (const auto Key : Wanted)
        {
            if (Installed.Contains(Key) || Covered.Contains(Key)) continue;
            if (!Snapshot) Snapshot = MakeShared<FHomeTerrain>(Field.GeometrySnapshot(ESurfaceSource::Colored));
            Request = Key;
            Work = Async(EAsyncExecution::ThreadPool, [Source = Snapshot, Key]
            {
                auto Chunk = BuildChunk(*Source, Key);
                if (Chunk.Result == EChunkResult::Surface)
                    ColorSurface(Chunk.Mesh, FIntVector(0), *Source, true);
                return Chunk;
            });
            break;
        }
    }
}
