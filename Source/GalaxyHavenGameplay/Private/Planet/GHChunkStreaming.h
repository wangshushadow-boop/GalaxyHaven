#pragma once

#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCatalog.h"
#include <gametools/voxel/demand.hpp>

class AActor;
class UGHBuildingSync;

namespace GH::Planet
{
    const UGHBuildingSync* LocalSync(const UWorld& World);
    // 动态组初次安装前不应用物理复制，接触区必须取服务器最新姿态。
    FTransform PendingPose(const AActor& Actor);
    inline constexpr double ContactMarginCm = 300.;

    // 单元有唯一归属。构网时读取两端共享格点和法线邻域。
    TOptional<FChunkKey> ChunkAt(FVector LocalM);
    inline bool ChunkKeyLess(FChunkKey A, FChunkKey B)
    {
        if (A.X != B.X) return A.X < B.X;
        if (A.Y != B.Y) return A.Y < B.Y;
        return A.Z < B.Z;
    }

    // 按优先级排列。取到 Active 为安装集，到 Preload 为准备集，到 Cache 为保留集。
    using EChunkTier = gametools::voxel::ChunkTier;
    struct FChunkRequest
    {
        FChunkKey Key;
        gametools::voxel::ChunkPriority Priority;
    };

    // 每次从当前需求源重新合并。单次范围查询失败时不写入部分结果。
    class FChunkDemand
    {
    public:
        [[nodiscard]] bool AddObserver(FVector LocalM, const FGHStreamingRadii& Radii);
        void Append(const FChunkDemand& Other)
        {
            for (const auto& [Key, Priority] : Other.Requests) Requests.FindOrAdd(Key).merge(Priority);
        }
        [[nodiscard]] bool RequireSphere(FVector CenterM, double RadiusM);
        [[nodiscard]] bool RequireWorld(const FPlanetFrame& Frame, const FBox& BoundsCm, double MarginCm);
        void Require(FChunkKey Key) { Requests.FindOrAdd(Key).merge({EChunkTier::Required, 0., false}); }
        [[nodiscard]] bool AddBox(const FBox& BoundsM, double MarginM, bool bPrediction = false);
        bool Contains(FChunkKey Key) const { return Requests.Contains(Key); }
        void Subscribe(const TSet<FChunkKey>& Previous, TSet<FChunkKey>& Keys) const;
        TArray<FChunkRequest> Ordered() const;
        // 仅收集必需块。需要按坐标或距离排序的调用方分别使用 ChunkKeyLess 和 Ordered。
        TArray<FChunkKey> RequiredKeys() const;

    private:
        bool AddSphere(FVector CenterM, double RadiusM, const gametools::voxel::ChunkBands* Bands);
        TMap<FChunkKey, gametools::voxel::ChunkPriority> Requests;
    };
}
