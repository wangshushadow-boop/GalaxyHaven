#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHShapeBounds.h"
#include "Building/GHSupportIndex.h"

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
        TArray<FPiece> Model;
        Model.Reserve(Members.Num());
        for (int32 I : Members)
        {
            if (Removed.Contains(I)) continue;
            const auto& P = Parts[I];
            Model.Add(Shortened && P.Id == Shortened->Id ? *Shortened : P);
        }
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
        const FGHBuildTuning& Settings, FLoadRules Rules, bool bDrag)
    {
        TSet<int32> Roots;
        for (const auto& P : Out.Added) Load::Include(Roots,P,Parts);
        // 组合移位时同时检查原支点离开后留下的结构。
        TSet<int32> Retired;
        for (int32 Index : Out.Retired)
        {
            Roots.Add(Parts[Index].FloorId);
            Retired.Add(Index);
        }
        // 事后补柱尚无旧接头，先按组合包围盒筛选邻件，再按单件范围纳入可能相接的基准。
        const auto* Grid = Load::GridFor(Parts,Rules);
        TArray<FBox> Boxes;
        Boxes.Reserve(Out.Added.Num());
        for (const auto& P : Out.Added)
            Boxes.Add(FBox::BuildAABB(FVector::ZeroVector,P.Extent()).TransformBy(P.Pose()).ExpandBy(.2));
        const Validation::FShapeBounds AddedBounds(MoveTemp(Boxes));
        Validation::FShapeBounds::FHits Hits;
        FBuildingGrid::Visit(Grid,Parts,AddedBounds.GetRegion(),[&](const FPiece& P)
        {
            if (Roots.Contains(P.FloorId)) return;
            AddedBounds.Find(FBox::BuildAABB(FVector::ZeroVector,P.Extent()).TransformBy(P.Pose()),Hits);
            if (!Hits.IsEmpty()) Roots.Add(P.FloorId);
        });
        auto Members = Load::Members(Roots,Parts,Grid);
        Members.Sort();
        // 试算直接使用受影响结构的副本。只有拖建需要跳过孤岛时才重新取一次原结构。
        const auto Check = [&](TSet<int32>* Unsupported)
        {
            TArray<FPiece> Existing;
            Existing.Reserve(Members.Num()+Out.Added.Num());
            for (int32 Index : Members)
                if (!Retired.Contains(Index)) Existing.Add(Parts[Index]);
            return Validation::CheckBatch(MoveTemp(Existing),Out.Added,Settings,Rules,Out.Problem,Unsupported);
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
