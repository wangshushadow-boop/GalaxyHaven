#pragma once

#include "Building/GHHomeBuilding.h"
#include "Containers/Queue.h"

namespace GH::Building
{
    // 碰撞盒下标可能被场景重建复用。记录命中时的构件编号和主盒，提交前再核对。
    struct FImpact
    {
        int32 Index = INDEX_NONE;
        int32 Id = 0;
        TWeakObjectPtr<UGHBuildingBox> Body;
        FVector Impulse = FVector::ZeroVector;
    };

    // 只在游戏线程访问。每个构件排一次，重复接触只保留最大的单次冲量。
    class FImpactQueue
    {
    public:
        bool Enqueue(const FPiece& Part, int32 Index, FVector Impulse, double SpeedLimit);
        void Retain(const FImpact& Hit);
        void Take(int32 Budget, TArray<FImpact>& Out);
        int32 Num() const { return Targets.Num(); }
        const auto& Pending() const { return Targets; }

    private:
        TQueue<int32> Order;
        TMap<int32, FImpact> Targets;
    };

    // 现场按编号递增。只暂存实际撤锚或断边的目标，旧碰撞和已移交记录无效。
    bool PlanImpacts(const TArray<FPiece>& Parts, TConstArrayView<FImpact> Hits, FStructureEdit& Edit);

    // 二次撞击只允许移除当前组内既有接头。预演成功后才替换旧刚体，所有下标相对本组。
    bool PlanDebrisSplit(TArray<FPiece>& Group, int32 TargetId, double Speed, double Threshold,
        TArray<TArray<int32>>& OutGroups);
    // 无主动断边时只按剩余接面分组。清空的成员保留历史编号，不参与分组。
    bool RegroupDebris(TArray<FPiece>& Group, TArray<TArray<int32>>& OutGroups, int32 IsolateId = 0);
}
