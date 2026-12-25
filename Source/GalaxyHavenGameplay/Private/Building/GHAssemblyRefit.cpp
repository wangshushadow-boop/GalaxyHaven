#include "Building/GHAssemblyRefit.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"

namespace GH::Building::Blueprint
{
    namespace
    {
        // 根的现场编号尚未确定，按所在位置取候选，其余构件沿用占位索引。最后仍逐字段核实。
        Geometry::FSlotKey RefitSlot(const FPiece& P)
        {
            if (P.Id != P.FloorId) return Validation::Key(P);
            const auto V = P.Floor.GetLocation();
            const auto Cm = [](double N){ return int32(FMath::RoundToInt64(N)); };
            return {0,0,P.Kind,FIntPoint(Cm(V.X),Cm(V.Y)),Cm(V.Z)};
        }

        uint32 StockKey(const FGHPartSpec& Spec)
        {
            return uint32(Spec.Shape) | uint32(Spec.Material)<<8 | uint32(Spec.Finish)<<16;
        }

        EPlacement ValidateChange(const UWorld& World, const TArray<FPiece>& Parts, FConstructionPlan& Plan)
        {
            const auto Settings = Tuning(World);
            TSet<int32> Roots;
            TSet<int32> Retiring;
            for (int32 Index : Plan.Retired)
            {
                Roots.Add(Parts[Index].FloorId);
                Retiring.Add(Parts[Index].Id);
            }
            for (auto& P : Plan.Added)
            {
                Roots.Add(P.FloorId);
                const auto Space = Validation::CheckSpace(World,Parts,P,Settings,false,0,Plan.Retired);
                if (Space != EPlacement::Ready) return Space;
            }
            if (Roots.IsEmpty()) return EPlacement::Ready;
            Load::ExpandFloors(Roots,Parts,Plan.Added);
            TArray<FPiece> Fixed;
            for (int32 I = 0; I < Parts.Num(); ++I)
            {
                const auto& P = Parts[I];
                if (!P.Fixed() || !Roots.Contains(P.FloorId) || Retiring.Contains(P.Id)) continue;
                // 选择外的挂件不可悄悄改挂或丢失。原组合之外的依赖需要一起选中。
                if (Retiring.Contains(P.FloorId) || Retiring.Contains(P.HostId) || Retiring.Contains(P.LinkId) ||
                    P.ExtraSupports.ContainsByPredicate([&](int32 Id){ return Retiring.Contains(Id); }))
                    return EPlacement::Conflict;
                Fixed.Add(P);
            }
            const auto Rules = LoadRules(World);
            if (Plan.Added.Num())
            {
                int32 Rejected = 0;
                return Validation::CheckBatch(Fixed,Plan.Added,Settings,Rules,Rejected);
            }
            return Validation::FirstUnstable(Fixed,Rules) ? EPlacement::NeedSupport : EPlacement::Ready;
        }
    }

    EPlacement PlanRefit(const UWorld& World, const TArray<FPiece>& Parts, const FBlueprintDesign& Design,
        const TArray<int32>& Selected, int32 Base, int32 Revision, FConstructionPlan& Out)
    {
        if (Revision < 0 || Revision == MAX_int32) return EPlacement::Limit;
        FBlueprintDesign Before;
        TArray<FPiece> Source;
        int32 Primary = 0;
        auto Status = CaptureBlueprint(Parts,Selected,Base,Before,Source,&Primary);
        if (Status != EPlacement::Ready) return Status;
        Status = ValidateLayout(Design);
        if (Status != EPlacement::Ready) return Status;
        if (bool(Primary) != !Design.Parts[0].FloorId) return EPlacement::Conflict;
        const auto* Anchor = Primary ? Parts.FindByPredicate([&](const auto& P){return P.Id == Primary && P.Fixed();})
                                     : &Source[0];
        if (!Anchor) return EPlacement::Stale;
        FConstructionPlan Expanded;
        Status = Expand(Parts,Design,*Anchor,0,false,nullptr,Expanded);
        if (Status != EPlacement::Ready) return Status;

        TMultiMap<Geometry::FSlotKey,int32> Slots;
        for (int32 I = 0; I < Source.Num(); ++I) Slots.Add(RefitSlot(Source[I]),I);
        const TSet<int32> Selection(Selected);
        TMap<int32,int32> Original;
        for (int32 I = 0; I < Parts.Num(); ++I)
            if (Selection.Contains(Parts[I].Id)) Original.Add(Parts[I].Id,I);
        FConstructionPlan Plan;
        TMap<int32,int32> Remap;
        TSet<int32> Unchanged;
        int32 Last = Parts.Last().Id;
        for (auto& P : Expanded.Built)
        {
            const int32 Draft = P.Id;
            for (auto* Id : {&P.HostId,&P.LinkId,&P.FloorId})
                if (const auto* Actual = Remap.Find(*Id)) *Id = *Actual;
            for (auto& Id : P.ExtraSupports)
                if (const auto* Actual = Remap.Find(Id)) Id = *Actual;
            const bool bBase = P.FloorId == Draft;
            const auto Slot = RefitSlot(P);
            for (auto It = Slots.CreateConstKeyIterator(Slot); It; ++It)
            {
                const auto& Old = Source[It.Value()];
                if (Unchanged.Contains(Old.Id)) continue;
                auto Candidate = P;
                if (bBase) Candidate.FloorId = Old.Id;
                if (!SameMember(Candidate,Old)) continue;
                Unchanged.Add(Old.Id);
                P = Old;
                break;
            }
            if (P.Id == Draft)
            {
                if (P.Kind != EPart::Module) return EPlacement::Conflict;
                if (Last == MAX_int32) return EPlacement::Limit;
                P.Id = ++Last;
                if (bBase) P.FloorId = P.Id;
            }
            Remap.Add(Draft,P.Id);
            Plan.Built.Add(MoveTemp(P));
        }
        TMap<uint32,int32> Salvaged;
        for (const auto& Pair : Original)
        {
            if (Unchanged.Contains(Pair.Key)) continue;
            const auto& P = Parts[Pair.Value];
            if (P.Kind != EPart::Module || P.Drill.Edited() || !P.BrokenSupports.IsEmpty())
                return EPlacement::Conflict;
            Plan.Retired.Add(Pair.Value);
            ++Salvaged.FindOrAdd(StockKey(P.Spec));
        }
        Plan.Retired.Sort();
        AssignGroups(Design,-(Revision+1),Plan.Built);
        for (const auto& P : Plan.Built)
        {
            if (Unchanged.Contains(P.Id))
            {
                if (P.AssemblyPath != Parts[Original.FindChecked(P.Id)].AssemblyPath)
                    Plan.Kept.Add(P);
                continue;
            }
            // 只可复用这一笔实际拆下的完好同规格件，不能凭旧设计获得库存。
            auto* Quantity = Salvaged.Find(StockKey(P.Spec));
            if (Quantity && *Quantity > 0) --*Quantity;
            else if (!Plan.Cost.AddModule(P.Spec)) return EPlacement::Invalid;
            Plan.Added.Add(P);
        }
        Status = ValidateChange(World,Parts,Plan);
        if (Status != EPlacement::Ready) return Status;
        Out = MoveTemp(Plan);
        return EPlacement::Ready;
    }
}
