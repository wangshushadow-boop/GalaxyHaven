#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeScene.h"
#include "GameToolsSpace.h"
#include <gametools/math/grid.hpp>
#include <gametools/voxel/chunk.hpp>

namespace GH::Planet
{
    namespace
    {
        constexpr int32 ChunkEdge = FHomeTerrain::ChunkSize;
        constexpr int32 ChunkBorder = FHomeTerrain::ChunkHalo;
        // 含两端相切的块，限制单个需求源的候选数。
        constexpr int32 MaxSpan = int32(2 * FGHStreamingRadii::MaxCacheM / ChunkEdge) + 2;
        constexpr int32 MaxCandidates = MaxSpan * MaxSpan * MaxSpan;

        bool FitsChunk(const gametools::math::GridKey& Key)
        {
            // 整个采样范围都必须能用游戏格点表示。
            for (const auto K : Key)
                if (K < (MIN_int32 + ChunkBorder) / ChunkEdge ||
                    K > (MAX_int32 - ChunkEdge - ChunkBorder) / ChunkEdge) return false;
            return true;
        }

        FIntVector GridVector(const gametools::voxel::Coord& V)
        {
            return FIntVector(int32(V[0]), int32(V[1]), int32(V[2]));
        }
    }

    FTransform PendingPose(const AActor& Actor)
    {
        const auto& Motion = Actor.GetReplicatedMovement();
        if (!Motion.bRepPhysics) return Actor.GetActorTransform();
        return FTransform(Motion.Rotation, FRepMovement::RebaseOntoLocalOrigin(Motion.Location, &Actor));
    }

    TOptional<FChunkKey> ChunkAt(FVector LocalM)
    {
        if (LocalM.ContainsNaN() || LocalM.GetAbsMax() > MAX_int32) return {};
        const auto Cell = gametools::voxel::split_cell({FMath::FloorToInt(LocalM.X),
            FMath::FloorToInt(LocalM.Y), FMath::FloorToInt(LocalM.Z)}, ChunkEdge);
        if (!Cell || !FitsChunk(Cell->chunk)) return {};
        return GridVector(Cell->chunk);
    }

    TOptional<FChunkSamples> FChunkSamples::ForKey(FChunkKey InKey)
    {
        const gametools::voxel::Coord K{InKey.X, InKey.Y, InKey.Z};
        if (!FitsChunk(K)) return {};
        const auto Range = gametools::voxel::chunk_samples(K, ChunkEdge, ChunkBorder);
        if (!Range) return {};
        return FChunkSamples{InKey, GridVector(Range->min), GridVector(Range->max)};
    }

    void FChunkDemand::Merge(FChunkRequest Request)
    {
        if (auto* Existing = Requests.Find(Request.Key)) Existing->Priority.merge(Request.Priority);
        else Requests.Add(Request.Key, Request);
    }

    bool FChunkDemand::AddObserver(FVector LocalM, const FGHStreamingRadii& Radii)
    {
        const auto Bands = gametools::voxel::ChunkBands::make(Radii.CoreM, Radii.ActiveM, Radii.PreloadM, Radii.CacheM);
        return Bands && AddSphere(LocalM, Radii.CacheM, &*Bands);
    }

    bool FChunkDemand::RequireSphere(FVector CenterM, double RadiusM)
    {
        return AddSphere(CenterM, RadiusM, nullptr);
    }

    bool FChunkDemand::RequireWorld(const FPlanetFrame& Frame, const FBox& BoundsCm, double MarginCm)
    {
        const auto Range = FChunkBox::FromWorld(Frame, BoundsCm, MarginCm);
        if (!Range) return false;
        Range->Visit([this](FChunkKey Key) { Require(Key); });
        return true;
    }

    bool FChunkDemand::AddSphere(FVector CenterM, double RadiusM, const gametools::voxel::ChunkBands* Bands)
    {
        std::vector<gametools::math::GridHit> Hits;
        if (!gametools::math::query_grid_sphere(Axes(CenterM), RadiusM, ChunkEdge, MaxCandidates, Hits)) return false;
        for (const auto& Hit : Hits)
            if (!FitsChunk(Hit.key)) return false;
        for (const auto& Hit : Hits)
        {
            // 闭球查询已保证距离有限且在同一缓存半径内。
            const auto Priority = Bands ? *Bands->observe(Hit.distance_squared) :
                gametools::voxel::ChunkPriority{EChunkTier::Required, Hit.distance_squared, false};
            Merge({GridVector(Hit.key), Priority});
        }
        return true;
    }

    TOptional<FChunkBox> FChunkBox::Query(const FBox& BoundsM, double MarginM)
    {
        const auto Range = gametools::math::grid_range(ToAabb(BoundsM), ChunkEdge, MarginM);
        if (!Range || !FitsChunk(Range->min) || !FitsChunk(Range->max)) return {};
        const FChunkKey Lo = GridVector(Range->min), Hi = GridVector(Range->max);
        int32 Budget = MaxCandidates;
        for (int32 I = 0; I < 3; ++I)
        {
            const int32 Width = Hi[I] - Lo[I] + 1;
            if (Width <= 0 || Width > Budget) return {};
            Budget /= Width;
        }
        return FChunkBox{Lo, Hi};
    }

    TOptional<FChunkBox> FChunkBox::FromWorld(const FPlanetFrame& Frame, const FBox& BoundsCm, double MarginCm)
    {
        if (!BoundsCm.IsValid || BoundsCm.ContainsNaN()) return {};
        return Query(FBox(Frame.ToLocal(BoundsCm.Min), Frame.ToLocal(BoundsCm.Max)), MarginCm / 100.);
    }

    bool FChunkDemand::AddBox(const FBox& BoundsM, double MarginM, bool bPrediction)
    {
        const auto Range = FChunkBox::Query(BoundsM, MarginM);
        if (!Range) return false;
        const auto Tier = bPrediction ? EChunkTier::Preload : EChunkTier::Required;
        const FVector Center = BoundsM.GetCenter();
        Range->Visit([&](FChunkKey Key)
        {
            const FVector Min = FVector(Key) * ChunkEdge;
            const FBox Box(Min, Min + FVector(ChunkEdge));
            Merge({Key, {Tier, Box.ComputeSquaredDistanceToPoint(Center), bPrediction}});
        });
        return true;
    }

    void FChunkDemand::Subscribe(const TSet<FChunkKey>& Previous, TSet<FChunkKey>& Keys) const
    {
        // 内圈提前取数，缓存圈只续订已收到的块。网络集合不需要按距离排序。
        for (const auto& [Key, Request] : Requests)
            if (Request.Priority.subscribe(Previous.Contains(Key))) Keys.Add(Key);
    }

    TArray<FChunkRequest> FChunkDemand::Ordered() const
    {
        TArray<FChunkRequest> Result;
        Requests.GenerateValueArray(Result);
        Result.Sort([](const FChunkRequest& A, const FChunkRequest& B)
        {
            return A.Priority == B.Priority ? ChunkKeyLess(A.Key, B.Key) : A.Priority < B.Priority;
        });
        return Result;
    }

    TArray<FChunkKey> FChunkDemand::Keys(EChunkTier Through) const
    {
        TArray<FChunkKey> Result;
        for (const auto& Request : Ordered())
        {
            if (Request.Priority.tier > Through) break;
            Result.Add(Request.Key);
        }
        return Result;
    }
}
