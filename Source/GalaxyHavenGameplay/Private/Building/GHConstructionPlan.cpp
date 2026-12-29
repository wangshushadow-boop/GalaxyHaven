#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildValidation.h"
#include "GameToolsSpace.h"
#include "Building/GHSupportIndex.h"
#include "Algo/BinarySearch.h"

namespace GH::Building::Construction
{

    // 先沿原连接找全两侧，再移除本轮腾空的槽位。新件和已报价成员都不在撤下清单内。
    static TArray<int32> SelectMembers(TSet<int32>& Roots, const TArray<FPiece>& Parts,
        const FBuildingGrid* Grid, TConstArrayView<int32> Retired, const FPendingParts* Accepted = nullptr)
    {
        TSet<int32> Removed;
        for (int32 I : Retired)
        {
            Roots.Add(Parts[I].FloorId);
            Removed.Add(I);
        }
        auto Members = Load::Members(Roots,Parts,Grid,Accepted);
        if (!Removed.IsEmpty()) Members.RemoveAll([&](int32 I) { return Removed.Contains(I); });
        Members.Sort();
        return Members;
    }

    EPlacement CheckCut(const TArray<FPiece>& Parts, FConstructionPlan& Plan, FLoadRules Rules)
    {
        Plan.LostConnections.Reset();
        const auto* Grid = Load::GridFor(Parts,Rules);
        FBuildingGrid Local;
        TSet<int32> Roots;
        FStructureEdit Edit;
        FStockModel Model{Parts,Edit,{}};
        int32 Slot = INDEX_NONE;
        if (!Plan.Updated.IsEmpty())
        {
            if (!Grid || Grid->Num() != Parts.Num())
            {
                Local.Reset(Parts);
                Grid = &Local;
            }
            const auto& Shortened = Plan.Updated[0];
            Slot = Grid->FindSlot(Shortened.Id);
            if (Slot == INDEX_NONE) return EPlacement::Invalid;
            Edit.Add(Slot,Shortened);
            Edit.ContactIds.Add(Shortened.Id);
            for (int32 N = 0; N < Plan.Added.Num(); ++N)
            {
                const auto& Piece = Plan.Added[N];
                Edit.Add(Parts.Num()+N,Piece);
                Edit.ContactIds.Add(Piece.Id);
                Edit.FragmentSources.Add(Piece.Id,Shortened.Id);
            }
            Edit.bRejectDuplicate = true;
            // 与提交共用接头迁移和邻域重建，避免预览时将转给新片的支撑误判为丢失。
            if (!Model.Prepare(*Grid)) return EPlacement::Occupied;
            for (int32 I : Edit.Changed) Load::Include(Roots,Model[I],Parts,Grid);
        }
        auto Members = SelectMembers(Roots,Parts,Grid,Plan.Retired);
        if (Slot != INDEX_NONE)
        {
            const auto& Before = Parts[Slot];
            // Prepare 只追加受影响的邻件，前面仍是原件和各新片。
            const auto Kept = MakeArrayView(Edit.Pending).Left(1+Plan.Added.Num());
            for (int32 I : Members)
            {
                if (!Before.Supports(Parts[I]) && !Parts[I].Supports(Before)) continue;
                const auto& Other = Model[I];
                if (!Kept.ContainsByPredicate([&](const FPiece& Piece)
                {
                    return Other.Supports(Piece) || Piece.Supports(Other);
                })) Plan.LostConnections.Add(I);
            }
            for (int32 N = 0; N < Plan.Added.Num(); ++N) Members.Add(Parts.Num()+N);
        }
        if (Members.IsEmpty()) return EPlacement::Ready;
        const auto Status = Model.Inspect(Members,Rules,Plan.Problem);
        if (Status != EPlacement::Ready && Status != EPlacement::NeedSupport) return Status;
        Plan.bRisk = Status == EPlacement::NeedSupport || Plan.Problem > 0;
        return EPlacement::Ready;
    }

    EPlacement CheckStructure(const TArray<FPiece>& Parts, FConstructionPlan& Out,
        FLoadRules Rules, bool bDrag, const FPendingParts* Accepted)
    {
        const auto* Grid = Load::GridFor(Parts,Rules);
        TSet<int32> Roots;
        for (const auto& P : Out.Added)
        {
            Load::Include(Roots,P,Parts,Grid);
            if (Accepted) Load::Include(Roots,P,Accepted->Parts,&Accepted->Grid);
        }
        const auto& Tail = Accepted && !Accepted->Parts.IsEmpty() ? Accepted->Parts : Parts;
        const int32 Last = Tail.IsEmpty() ? 0 : Tail.Last().Id;
        // 全新编号没有旧接头。原位改组可能复用旧编号，仍须检查离开原位置后留下的远端引用。
        const bool bAppend = Out.Retired.IsEmpty() &&
            !Out.Added.ContainsByPredicate([&](const FPiece& P) { return P.Id <= Last; });
        TArray<int32> Nearby;
        // 事后补柱尚无旧接头，先筛组合范围，再按单件包围盒纳入可能相接的基准。
        std::vector<Aabb> Boxes;
        Boxes.reserve(Out.Added.Num());
        for (const auto& P : Out.Added) Boxes.push_back(ToAabb(P.WorldBounds()).expanded(.2));
        const AabbIndex AddedBounds(MoveTemp(Boxes));
        std::vector<int32> Hits;
        const auto Region = ToBox(AddedBounds.region());
        const auto Collect = [&](const FBuildingGrid* Index, const TArray<FPiece>& Source, int32 Base)
        {
            FBuildingGrid::Visit(Index,Source,Region,[&](const FPiece& P)
            {
                if (!bAppend && Roots.Contains(P.FloorId)) return;
                AddedBounds.find(ToAabb(P.WorldBounds()),Hits);
                if (Hits.empty()) return;
                Roots.Add(P.FloorId);
                if (bAppend) Nearby.Add(Base+int32(&P-Source.GetData()));
            });
        };
        Collect(Grid,Parts,0);
        if (Accepted) Collect(&Accepted->Grid,Accepted->Parts,Parts.Num());
        auto Members = SelectMembers(Roots,Parts,Grid,Out.Retired,Accepted);
        const int32 Existing = Members.Num();
        // 孤岛剔除只改变本组。复用原候选和支撑域，重新暂存接头，丢弃首轮试写。
        const auto Check = [&](TSet<int32>* Unsupported)
        {
            Members.SetNum(Existing,EAllowShrinking::No);
            FStructureEdit Edit;
            FStockModel Model{Parts,Edit,{},{},Out.Added};
            if (Accepted) Model.Accepted = Accepted->Parts;
            const auto Status = Validation::CheckBatch(Model,Members,bAppend ? Nearby : Members,Rules,Out.Problem,Unsupported);
#if WITH_DEV_AUTOMATION_TESTS
            if (auto* Sample = Baseline::FSample::Current)
            {
                ++Sample->BatchChecks;
                Sample->BatchMembers += Existing;
                if (Accepted) Sample->BatchPrior += Existing-Algo::LowerBound(MakeArrayView(Members).Left(Existing),Parts.Num());
                Sample->BatchNearby += bAppend ? Nearby.Num() : Existing;
                for (int32 Slot : Edit.Changed)
                {
                    if (Slot < Parts.Num()) ++Sample->BatchExisting;
                    else if (Slot < Parts.Num()+Model.Accepted.Num()) ++Sample->BatchAccepted;
                    else ++Sample->BatchNew;
                }
            }
#endif
            return Status;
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
