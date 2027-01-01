#pragma once

#include "AI/GHNavigationGoal.h"
#include "AI/GHSurfaceTraversal.h"

class AGHHomeScene;

namespace GH::AI
{
    // 同一地点重开场景时修订号可能不变，不同个体也可能拥有相同的生命代次。
    struct FPathStamp
    {
        TWeakObjectPtr<AGHHomeScene> Scene;
        int32 TerrainRevision = 0;
        int32 BuildingRevision = 0;
        TWeakObjectPtr<AGHWildBeast> Beast;
        int32 Encounter = 0;
        uint64 RequestId = 0;
        TOptional<FGHActorIntent> Target; // 回巢时为空
        bool operator==(const FPathStamp&) const = default;
    };

    struct FPathQuery
    {
        static constexpr int32 MaxNodes = 512;
        static constexpr int32 DefaultNodes = 128;
        FPathStamp Stamp;
        FSurfaceGoal Goal;
        FVector StartCm = FVector::ZeroVector;
        FVector HomeCm = FVector::ZeroVector;
        double LeashCm = 0.;
        double ClearanceCm = WildClearance;
        int32 NodeBudget = DefaultNodes;
    };

    enum class EPathStatus : uint8 { Found, NoPath, BudgetExceeded, Stale, Pending };
    enum class EPathReject : uint8 { None, Scene, Terrain, Building, Beast, Encounter, Request, Target, Goal, Blocked };

    struct FPathResult
    {
        FPathStamp Stamp;
        EPathStatus Status = EPathStatus::Stale;
        EPathReject Reject = EPathReject::None;
        TArray<FVector> PointsCm; // 仅存真实路点，起点已满足目标时成功且为空
        int32 Expanded = 0; // 本次从世界预算中扣除的节点数
        FBox PendingArea{ForceInit}; // 缺块时只保留待查区域，重试从新位置和最新修订重新规划。
    };

    // 排队和直接移动尚未发起搜索，只核对实体、生命代次和行为阶段。
    EPathReject CheckPathOwner(const FPathStamp& Stamp, const UWorld* World);
    EPathReject CheckPathStamp(const FPathStamp& Stamp);
    // 游戏线程同步查询。预算耗尽时不保留图，也不返回部分路线。
    FPathResult FindRoute(const FPathQuery& Query, FWildCostStep* Cost = nullptr);
}
