#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHConstruction.h"

struct FGHInventorySnapshot;
namespace gametools::destruction { struct CollapsePlan; }

namespace GH::Building::Baseline
{
    bool Enabled();
    uint32 InventoryDigest(const FGHInventorySnapshot& Snapshot);

    // 每次本地预览、专服裁决或副本应用各记一条。专服内部复算归到本次裁决。
    struct FSample
    {
        static thread_local FSample* Current;
        double Start = 0.;
        double Contacts = 0., Structure = 0., Commit = 0., Copy = 0., Validate = 0., Install = 0.;
        // 建立实体含注册。启用碰撞与通知外观分别计时。
        double InstallGrid = 0., MakeBody = 0., RegisterBox = 0., EnableBody = 0., NotifyBody = 0.;
        int32 Boxes = 0;
        int64 Copied = 0, Scanned = 0, Pairs = 0, OldPairs = 0, Nodes = 0, Edges = 0, Rounds = 0;
        int64 FloorVisits = 0, FloorRemoved = 0;
        // Passes 含最终确认轮，Rounds 沿用断裂记录数。
        double Graph = 0., Joints = 0., Solve = 0., Compare = 0.;
        int64 JointCold = 0, JointGeometry = 0, JointCuts = 0, JointHits = 0;
        int64 JointBroken = 0, JointDirect = 0, JointChecks = 0, JointDifferences = 0;
        int64 GraphBuilds = 0, GraphHits = 0, GraphBytes = 0, Passes = 0, Folded = 0, Differences = 0;
        // 同一笔拖建累计布局构造、命中和内部候选对，缓存容量只取峰值。
        int64 LayoutBuilds = 0, LayoutHits = 0, LayoutDiscarded = 0, LayoutPairs = 0, LayoutBytes = 0;
        int32 Layers = 1;
        int64 BatchChecks = 0, BatchMembers = 0, BatchPrior = 0, BatchNearby = 0;
        int64 BatchExisting = 0, BatchAccepted = 0, BatchNew = 0;
        int32 Added = 0, Updated = 0, Retired = 0, Reused = 0, Skipped = 0, Shortage = 0, Risk = 0;
        uint32 PlanDigest = 0, Fracture = 0, BeforeStock = 0, AfterStock = 0;

        FSample();
        ~FSample();
        void Record(const FConstructionPlan& Plan, const FGHBuildRequest& Actual);
        void RecordCollapse(const gametools::destruction::CollapsePlan& Plan);
        void Finish(const TCHAR* Phase, int32 Action, int32 Pattern, int32 Revision, int32 Result,
            int32 World, double Elapsed);
    };

    // 只读借用返回值，涵盖提前拒绝。预览未经过裁决，结果字段用 -1。
    struct FPreview
    {
        FSample Sample;
        EGHBuildAction Action;
        EGHBuildPattern Pattern;
        const FConstructionPlan& Plan;
        const FGHBuildRequest& Actual;
        int32 World;
        ~FPreview();
    };

    struct FStage
    {
        explicit FStage(double FSample::* Field);
        ~FStage() { Stop(); }
        void Stop(int32 Copied = 0);
    private:
        double* Total;
        double Begin;
    };
}
#endif
