#pragma once

#include "Planet/GHHomeTerrain.h"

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

    struct FChunkRadii
    {
        double CoreM, ActiveM, PreloadM, CacheM;
    };
    inline constexpr FChunkRadii HomeRadii{24., 48., 72., 96.};
    inline constexpr FChunkRadii ForestRadii{48., 96., 144., 192.};

    // 按优先级排列。取到 Active 为安装集，到 Preload 为准备集，到 Cache 为保留集。
    enum class EChunkTier : uint8 { Required, Core, Active, Preload, Cache };
    struct FChunkRequest
    {
        FChunkKey Key;
        EChunkTier Tier;
        double DistanceSquaredM;
        bool bAhead;
    };

    // 每次从当前需求源重新合并。单次范围查询失败时不写入部分结果。
    class FChunkDemand
    {
    public:
        [[nodiscard]] bool AddObserver(FVector WorldCm, FChunkRadii Radii);
        void Append(const FChunkDemand& Other)
        {
            for (const auto& Pair : Other.Requests) Merge(Pair.Value);
        }
        [[nodiscard]] bool RequireSphere(FVector CenterM, double RadiusM);
        [[nodiscard]] bool RequireWorld(const FBox& BoundsCm, double MarginCm);
        void Require(FChunkKey Key) { Merge({Key, EChunkTier::Required, 0., false}); }
        [[nodiscard]] bool AddBox(const FBox& BoundsM, double MarginM, bool bPrediction = false);
        bool Contains(FChunkKey Key) const { return Requests.Contains(Key); }
        void Subscribe(const TSet<FChunkKey>& Previous, TSet<FChunkKey>& Keys) const;
        TArray<FChunkRequest> Ordered() const;
        TArray<FChunkKey> Keys(EChunkTier Through) const;

    private:
        bool AddSphere(FVector CenterM, double RadiusM, const FChunkRadii* Radii);
        void Merge(FChunkRequest Request);
        TMap<FChunkKey, FChunkRequest> Requests;
    };
}
