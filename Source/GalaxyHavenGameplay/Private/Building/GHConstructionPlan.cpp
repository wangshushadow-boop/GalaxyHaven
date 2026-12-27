#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"
#include "GameToolsSpace.h"
#include "Building/GHSupportIndex.h"
#include "Algo/BinarySearch.h"

namespace GH::Building::Construction
{

    // 单件截短、拆除和移除子组都只试算修改前所在的承载范围，包含切断后失去连接的另一侧。
    EPlacement CheckCut(const TArray<FPiece>& Parts, FConstructionPlan& Plan, FLoadRules Rules)
    {
        TSet<int32> Roots;
        TSet<int32> Removed;
        for (int32 Index : Plan.Retired)
        {
            Roots.Add(Parts[Index].FloorId);
            Removed.Add(Index);
        }
        const FPiece* Shortened = Plan.Updated.IsEmpty() ? nullptr : &Plan.Updated[0];
        if (Shortened) Roots.Add(Shortened->FloorId);
        auto Members = Load::Members(Roots,Parts,Load::GridFor(Parts,Rules));
        Members.Sort();
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
        TArray<FPiece> Model;
        Model.Reserve(Members.Num());
        for (int32 I : Members)
        {
            if (Removed.Contains(I)) continue;
            const auto& P = Parts[I];
            Model.Add(Shortened && P.Id == Shortened->Id ? *Shortened : P);
        }
#if WITH_DEV_AUTOMATION_TESTS
        CopyTime.Stop(Model.Num());
#endif
        if (Model.IsEmpty()) return EPlacement::Ready;
        if (Shortened)
        {
            TArray<int32> Updated;
            if (!RebuildContacts(Model,{Shortened->Id},Updated,true)) return EPlacement::Occupied;
        }
        const auto Status = Validation::CheckLoad(Model,Rules,Plan.Problem);
        if (Status != EPlacement::Ready && Status != EPlacement::NeedSupport) return Status;
        Plan.bRisk = Status == EPlacement::NeedSupport || Plan.Problem > 0;
        return EPlacement::Ready;
    }

    EPlacement CheckStructure(const TArray<FPiece>& Parts, FConstructionPlan& Out,
        FLoadRules Rules, bool bDrag, const FPendingParts* Accepted)
    {
        TSet<int32> Roots;
        for (const auto& P : Out.Added)
        {
            Load::Include(Roots,P,Parts);
            if (Accepted) Load::Include(Roots,P,Accepted->Parts);
        }
        // 组合移位时同时检查原支点离开后留下的结构。
        TSet<int32> Retired;
        for (int32 Index : Out.Retired)
        {
            Roots.Add(Parts[Index].FloorId);
            Retired.Add(Index);
        }
        // 事后补柱尚无旧接头，先按组合包围盒筛选邻件，再按单件范围纳入可能相接的基准。
        const auto* Grid = Load::GridFor(Parts,Rules);
        std::vector<Aabb> Boxes;
        Boxes.reserve(Out.Added.Num());
        for (const auto& P : Out.Added) Boxes.push_back(ToAabb(P.WorldBounds()).expanded(.2));
        const AabbIndex AddedBounds(MoveTemp(Boxes));
        std::vector<int32> Hits;
        FBuildingGrid::Visit(Grid,Parts,ToBox(AddedBounds.region()),[&](const FPiece& P)
        {
            if (Roots.Contains(P.FloorId)) return;
            AddedBounds.find(ToAabb(P.WorldBounds()),Hits);
            if (!Hits.empty()) Roots.Add(P.FloorId);
        },Accepted);
        auto Members = Load::Members(Roots,Parts,Grid,Accepted);
        Members.Sort();
        // 试算直接使用受影响结构的副本。只有拖建需要跳过孤岛时才重新取一次原结构。
        const auto Check = [&](TSet<int32>* Unsupported)
        {
#if WITH_DEV_AUTOMATION_TESTS
            Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
            TArray<FPiece> Existing;
            Existing.Reserve(Members.Num()+Out.Added.Num());
            for (int32 Index : Members)
                if (!Retired.Contains(Index))
                    Existing.Add(Index < Parts.Num() ? Parts[Index] : Accepted->Parts[Index-Parts.Num()]);
#if WITH_DEV_AUTOMATION_TESTS
            CopyTime.Stop(Existing.Num());
            if (auto* Sample = Baseline::FSample::Current)
            {
                // 已报价成员排在现场槽位之后。移除清单只引用现场，不能扣掉本批成员。
                const int32 Prior = Accepted ? Members.Num()-Algo::LowerBound(Members,Parts.Num()) : 0;
                ++Sample->BatchChecks;
                Sample->BatchExisting += Existing.Num()-Prior;
                Sample->BatchAccepted += Prior;
            }
#endif
            return Validation::CheckBatch(MoveTemp(Existing),Out.Added,Rules,Out.Problem,Unsupported);
        };
        TSet<int32> Unsupported;
        auto Result = Check(bDrag ? &Unsupported : nullptr);
        if (Result == EPlacement::NeedSupport && !Unsupported.IsEmpty())
        {
            // 接点可能来自拖动末端。等整片连通性确定后再跳过孤岛，组合仍必须整组通过。
            Out.Added.RemoveAll([&](const FPiece& P)
            {
                // 上层件也不能保留一个已经跳过的坐标基准。
                if (!Unsupported.Contains(P.Id) && !Unsupported.Contains(P.FloorId)) return false;
                Out.Skipped.Add(P);
                Out.RecordSkip(EPlacement::NeedSupport);
                return true;
            });
            if (Out.Added.IsEmpty()) return EPlacement::NeedSupport;
            Result = Check(nullptr);
        }
        return Result;
    }
}
