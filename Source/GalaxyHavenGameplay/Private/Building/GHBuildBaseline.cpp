#include "Building/GHBuildBaseline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Inventory/GHInventoryComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/Parse.h"
#include <gametools/destruction/collapse.hpp>

namespace GH::Building::Baseline
{
    thread_local FSample* FSample::Current = nullptr;

    bool Enabled()
    {
        static const bool bEnabled = FParse::Param(FCommandLine::Get(),TEXT("GHBuildBaseline"));
        return bEnabled;
    }

    uint32 InventoryDigest(const FGHInventorySnapshot& Snapshot)
    {
        uint32 Digest = uint32(Snapshot.Revision);
        const auto Add = [&](TConstArrayView<int32> Items)
        {
            Digest = HashCombineFast(Digest,uint32(Items.Num()));
            if (!Items.IsEmpty())
                Digest = FCrc::MemCrc32(Items.GetData(),Items.Num()*sizeof(int32),Digest);
        };
        const auto Totals = Snapshot.Layout.Materials();
        Add(Snapshot.Stock);
        Add(Totals ? TConstArrayView<int32>(Totals->data(),GH::Inventory::MaterialCount()) : TConstArrayView<int32>{});
        Add(Snapshot.Fractions);
        return Digest;
    }

    FSample::FSample()
    {
        if (!Current && Enabled())
        {
            Current = this;
            Start = FPlatformTime::Seconds();
        }
    }

    FSample::~FSample()
    {
        if (Current == this) Current = nullptr;
    }

    void FSample::Record(const FConstructionPlan& Plan, const FGHBuildRequest& Actual)
    {
        Added = Plan.Added.Num();
        Updated = Plan.Updated.Num();
        Retired = Plan.Retired.Num();
        Reused = Plan.ReusedCount;
        Skipped = Plan.SkippedCount;
        Shortage = Plan.Shortage;
        Risk = Plan.bRisk;
        Layers = Actual.Layers;
        // 只比较显式字段，跳过 FText、指针、随机蓝图号与结构体填充字节。
        const uint32 Fields[] = {Actual.PartitionDigest, Plan.ReuseDigest, uint32(Plan.Problem),
            uint32(Plan.Kept.Num()), uint32(Plan.SkipReasons.Num())};
        PlanDigest = FCrc::MemCrc32(Fields,sizeof(Fields));
        PlanDigest = FCrc::MemCrc32(Plan.Cost.Changes.data(),sizeof(Plan.Cost.Changes),PlanDigest);
        PlanDigest = FCrc::MemCrc32(Plan.Cost.Returns.data(),
            GH::Inventory::MaterialCount() * sizeof(Plan.Cost.Returns[0]), PlanDigest);
        for (const auto Reason : Plan.SkipReasons)
            PlanDigest = HashCombineFast(PlanDigest,uint32(Reason));
    }

    void FSample::RecordCollapse(const gametools::destruction::CollapsePlan& Plan)
    {
        Rounds += int64(Plan.rounds.size());
        // 长度也参与摘要，以区分同一批成员在不同轮次、不同脱落组中的分布。
        const auto Append = [&](const auto& Ids)
        {
            Fracture = HashCombineFast(Fracture,uint32(Ids.size()));
            if (!Ids.empty())
                Fracture = FCrc::MemCrc32(Ids.data(),int32(Ids.size()*sizeof(Ids[0])),Fracture);
        };
        for (const auto& Round : Plan.rounds)
        {
            Append(Round.revoked_anchors);
            Append(Round.overloaded_nodes);
            Append(Round.overloaded_edges);
            Append(Round.separated);
            Fracture = HashCombineFast(Fracture,uint32(Round.detached_groups.size()));
            for (const auto& Group : Round.detached_groups) Append(Group);
        }
    }

    FPreview::~FPreview()
    {
        if (!FSample::Current) return;
        const double Elapsed = FPlatformTime::Seconds()-Sample.Start;
        FSample::Current->Record(Plan,Actual);
        Sample.Finish(TEXT("preview"),int32(Action),int32(Pattern),Actual.Revision,-1,World,Elapsed);
    }

    void FSample::Finish(const TCHAR* Phase, int32 Action, int32 Pattern, int32 Revision, int32 Result,
        int32 World, double Elapsed)
    {
        if (Current != this) return;
        Current = nullptr;
        FString Detail;
        if (Action == int32(EGHBuildAction::Blueprint))
            Detail = FString::Printf(TEXT(" layout_builds=%lld layout_hits=%lld layout_discarded=%lld layout_pairs=%lld layout_bytes=%lld ")
                TEXT("layers=%d batch_checks=%lld batch_members=%lld batch_prior=%lld batch_nearby=%lld ")
                TEXT("batch_existing=%lld batch_accepted=%lld batch_new=%lld"),
                LayoutBuilds,LayoutHits,LayoutDiscarded,LayoutPairs,LayoutBytes,
                Layers,BatchChecks,BatchMembers,BatchPrior,BatchNearby,BatchExisting,BatchAccepted,BatchNew);
        if (FCString::Strcmp(Phase,TEXT("preview")) != 0)
            Detail += FString::Printf(TEXT(" install_grid_ms=%.6f make_body_ms=%.6f register_box_ms=%.6f ")
                TEXT("enable_body_ms=%.6f notify_body_ms=%.6f boxes=%d"),InstallGrid*1000.,MakeBody*1000.,
                RegisterBox*1000.,EnableBody*1000.,NotifyBody*1000.,Boxes);
        // 复制字节数只计构件本体，避免为了计数再遍历一次全部动态数组。
        UE_LOG(LogTemp,Display,TEXT("StockPerf sample phase=%s action=%d pattern=%d rev=%d result=%d world=%d elapsed_ms=%.6f ")
            TEXT("contacts_ms=%.6f structure_ms=%.6f commit_ms=%.6f copy_ms=%.6f copied=%lld copy_bytes=%lld ")
            TEXT("scanned=%lld pairs=%lld nodes=%lld edges=%lld rounds=%lld validate_ms=%.6f install_ms=%.6f old_pairs=%lld ")
            TEXT("graph_ms=%.6f solve_ms=%.6f compare_ms=%.6f graph_builds=%lld graph_hits=%lld graph_bytes=%lld ")
            TEXT("joints_ms=%.6f joint_cold=%lld joint_geometry=%lld joint_cuts=%lld joint_hits=%lld ")
            TEXT("joint_broken=%lld joint_direct=%lld joint_checks=%lld joint_differences=%lld ")
            TEXT("passes=%lld folded=%lld differences=%lld floor_visits=%lld floor_removed=%lld ")
            TEXT("added=%d updated=%d retired=%d reused=%d skipped=%d shortage=%d risk=%d plan=%u fracture=%u before_stock=%u after_stock=%u%s"),
            Phase,Action,Pattern,Revision,Result,World,Elapsed*1000.,
            Contacts*1000.,Structure*1000.,Commit*1000.,Copy*1000.,Copied,Copied*int64(sizeof(FPiece)),
            Scanned,Pairs,Nodes,Edges,Rounds,Validate*1000.,Install*1000.,OldPairs,
            Graph*1000.,Solve*1000.,Compare*1000.,GraphBuilds,GraphHits,GraphBytes,
            Joints*1000.,JointCold,JointGeometry,JointCuts,JointHits,JointBroken,JointDirect,JointChecks,JointDifferences,
            Passes,Folded,Differences,
            FloorVisits,FloorRemoved,
            Added,Updated,Retired,Reused,Skipped,Shortage,Risk,PlanDigest,Fracture,BeforeStock,AfterStock,*Detail);
    }

    FStage::FStage(double FSample::* Field)
        : Total(FSample::Current ? &(FSample::Current->*Field) : nullptr),
          Begin(Total ? FPlatformTime::Seconds() : 0.) {}

    void FStage::Stop(int32 Copied)
    {
        if (!Total) return;
        *Total += FPlatformTime::Seconds()-Begin;
        FSample::Current->Copied += Copied;
        Total = nullptr;
    }
}
#endif
