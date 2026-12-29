#include "Building/GHSupportIndex.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Algo/Unique.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModulePlacement.h"
#include "GameToolsSpace.h"

namespace GH::Building
{
    // 试算表与现场增量共用同一套精查、接头归属和断口裁剪规则。
    static bool Rebuild(const auto& Model, int32 Count, const int32* Slots, const TSet<int32>& Changed,
        bool bRejectDuplicate, auto Write)
    {
#if WITH_DEV_AUTOMATION_TESTS
        auto* const Sample = Baseline::FSample::Current;
        if (Sample) Sample->Scanned += Count;
#endif
        // 只有改动件可能产生新接头。用它们建树，旧结构只查询一次，不重建整座建筑的树。
        TArray<int32> Edited, Fractured;
        TMap<int32,int32> ById;
        ById.Reserve(Count);
        std::vector<Aabb> Boxes;
        Boxes.reserve(Changed.Num());
        for (int32 N = 0; N < Count; ++N)
        {
            const int32 I = Slots ? Slots[N] : N;
            const auto& P = Model[I];
            if (P.Kind != EPart::Module) continue;
            ById.Add(P.Id,I);
            if (!P.BrokenFaces.IsEmpty()) Fractured.Add(I);
            if (!P.Fixed() || !Changed.Contains(P.Id)) continue;
            Edited.Add(I);
            Boxes.push_back(ToAabb(P.WorldBounds()).expanded(Module::ContactToleranceCm));
        }
        const AabbIndex Bounds(MoveTemp(Boxes));
        std::vector<int32> Hits;
        struct FDelta
        {
            TArray<int32> Add, Remove;
        };
        TMap<int32,FDelta> Deltas;
        for (int32 N = 0; N < Count; ++N)
        {
            const int32 Index = Slots ? Slots[N] : N;
#if WITH_DEV_AUTOMATION_TESTS
            if (Sample) ++Sample->Scanned;
#endif
            const auto& Owner = Model[Index];
            if (Owner.Kind != EPart::Module || !Owner.Fixed()) continue;
            const bool bChanged = Changed.Contains(Owner.Id);
            // 截短后旧邻件可能完全落在新包围范围以外。先沿旧边剔除已不存在的接面。
            for (int32 K = 0; K < Owner.SupportCount(); ++K)
            {
                const int32 Other = Owner.SupportAt(K);
                if (!bChanged && !Changed.Contains(Other)) continue;
                const auto* J = ById.Find(Other);
                if (!J) continue;
                const auto& P = Model[*J];
                if (!P.Fixed()) continue; // 已离场的记录保留历史身份，不再参与分载。
                // 钻损只使旧边不传力。截短将整个原接面移走后才删除其身份。
#if WITH_DEV_AUTOMATION_TESTS
                if (Sample) ++Sample->OldPairs;
#endif
                if (Module::HasContactGeometry(P,Owner,false)) continue;
                if ((P.Drill.Edited() || Owner.Drill.Edited()) && Module::HasContactGeometry(P,Owner,true)) continue;
                Deltas.FindOrAdd(Index).Remove.AddUnique(Other);
            }
            if (Edited.IsEmpty()) continue;
            Bounds.find(ToAabb(Owner.WorldBounds()),Hits);
            for (const int32 J : Hits)
            {
                int32 A = Edited[J], B = Index;
                if (A == B || (bChanged && A > B)) continue;
#if WITH_DEV_AUTOMATION_TESTS
                if (Sample) ++Sample->Pairs;
#endif
                const auto& P = Model[A];
                const auto& Q = Model[B];
                // 服务端提交和客户端接收共用同一查重规则，部分穿插继续建立接头。
                if (bRejectDuplicate && Validation::IsDuplicate(P,Q)) return false;
                if (JointBroken(P,Q)) continue;
                // 已有单向边由持有者沿旧边检查。只有补边或更换持有者时才需要再查有效接面。
                const bool bDirect = P.ReferencesSupport(Q.Id), bReverse = Q.ReferencesSupport(P.Id);
                const bool bSwap = P.GroundModule() != Q.GroundModule() ? P.GroundModule() :
                    bDirect != bReverse ? bReverse : P.Id < Q.Id;
                if (bDirect != bReverse && bSwap == bReverse) continue;
                if (!Module::ContactFace(Q,P)) continue;
                if (bSwap) Swap(A,B);
                if (Model[B].ReferencesSupport(Model[A].Id))
                    Deltas.FindOrAdd(B).Remove.AddUnique(Model[A].Id);
                if (!Model[A].ReferencesSupport(Model[B].Id))
                    Deltas.FindOrAdd(A).Add.Add(Model[B].Id);
            }
        }
        for (auto& Pair : Deltas)
        {
            auto& P = Write(Pair.Key);
            auto& Delta = Pair.Value;
            TArray<int32> Links;
            for (int32 I = 0; I < P.SupportCount(); ++I)
                if (!Delta.Remove.Contains(P.SupportAt(I))) Links.Add(P.SupportAt(I));
            P.BrokenSupports.RemoveAll([&](int32 Id){ return Delta.Remove.Contains(Id); });
            P.BrokenFaces.RemoveAll([&](const FGHBrokenFace& Face){ return Delta.Remove.Contains(Face.LowerId); });
            Delta.Add.Sort();
            Links.Append(Delta.Add);
            P.HostId = Links.IsEmpty() ? 0 : Links[0];
            P.LinkId = Links.Num() < 2 ? 0 : Links[1];
            P.ExtraSupports.Reset();
            if (Links.Num() > 2) P.ExtraSupports.Append(Links.GetData()+2,Links.Num()-2);
        }
        // 整对接面仍有连接时，截短仍可能切掉其中一个断口。下件改变也要发布断口持有者。
        for (int32 I : Fractured)
        {
            for (int32 K = 0; K < Model[I].BrokenFaces.Num(); ++K)
            {
                const auto& Owner = Model[I];
                auto Face = Owner.BrokenFaces[K];
                if (!Changed.Contains(Owner.Id) && !Changed.Contains(Face.LowerId)) continue;
                const auto* J = ById.Find(Face.LowerId);
                if (!J) continue;
                const bool bKeep = Module::ClipBrokenFace(Model[*J],Owner,Face);
                const int32 Other = Owner.BrokenFaces.Find(Face);
                if (!bKeep || (Other != INDEX_NONE && Other < K))
                    Write(I).BrokenFaces.RemoveAt(K--,1,EAllowShrinking::No);
                else if (Face != Owner.BrokenFaces[K]) Write(I).BrokenFaces[K] = Face;
            }
        }
        return true;
    }

    bool RebuildContacts(TArray<FPiece>& Model, TConstArrayView<int32> ChangedIds, TArray<int32>& UpdatedIndices,
        bool bRejectDuplicate)
    {
        UpdatedIndices.Reset();
        if (ChangedIds.IsEmpty()) return true;
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage ContactTime(&Baseline::FSample::Contacts);
#endif
        TSet<int32> Changed;
        for (int32 Id : ChangedIds) Changed.Add(Id);
        if (!Rebuild(Model,Model.Num(),nullptr,Changed,bRejectDuplicate,[&](int32 I) -> FPiece&
        {
            UpdatedIndices.Add(I);
            return Model[I];
        })) return false;
        UpdatedIndices.Sort();
        UpdatedIndices.SetNum(Algo::Unique(UpdatedIndices),EAllowShrinking::No);
        return true;
    }

    FPiece& FStructureEdit::Add(int32 Index, const FPiece& Part)
    {
        Changed.Add(Index);
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
        auto& Added = Pending.Add_GetRef(Part);
#if WITH_DEV_AUTOMATION_TESTS
        CopyTime.Stop(1);
#endif
        return Added;
    }

    const FPiece& FStockModel::Source(int32 Slot) const
    {
        if (Scene.IsValidIndex(Slot)) return Scene[Slot];
        Slot -= Scene.Num();
        return Slot < Accepted.Num() ? Accepted[Slot] : Added[Slot-Accepted.Num()];
    }

    const FPiece& FStockModel::operator[](int32 Slot) const
    {
        const auto* Row = Rows.Find(Slot);
        return Row ? Edit.Pending[*Row] : Source(Slot);
    }

    FPiece& FStockModel::Write(int32 Slot)
    {
        if (const auto* Row = Rows.Find(Slot)) return Edit.Pending[*Row];
        Rows.Add(Slot,Edit.Pending.Num());
        return Edit.Add(Slot,Source(Slot));
    }

    // 沿原接头向实际接触的分片转移引用和断口。脱落组只处理本次试算的组员。
    static bool ReassignJoints(FStockModel& Model, const FBuildingGrid& Grid)
    {
        const auto& Sources = Model.Edit.FragmentSources;
        if (Sources.IsEmpty()) return true;
        const auto& Scene = Model.Scene;
        TMap<int32,TArray<int32>> Families;
        TSet<int32> Owners;
        int32 Count = 0;
        for (const int32 Slot : Model.Edit.Changed)
        {
            if (Scene.IsValidIndex(Slot))
            {
                // 脱落组已在试算表中集齐。组外即使仍有历史引用，也不参与组内重分配。
                if (Scene[Slot].GroupId) Owners.Add(Slot);
                continue;
            }
            const auto* Id = Sources.Find(Model[Slot].Id);
            if (!Id) continue;
            const int32 Source = Grid.FindSlot(*Id);
            if (!Model.Rows.Contains(Source) || !Scene.IsValidIndex(Source)) return false;
            auto& Family = Families.FindOrAdd(Source);
            if (Family.IsEmpty())
            {
                Family.Add(Source);
                Owners.Add(Source);
                if (!Scene[Source].GroupId) Grid.CollectUppers(*Id,Owners);
            }
            Family.Add(Slot);
            ++Count;
        }
        if (Count != Sources.Num()) return false;
        const auto Fragments = [&](const int32& Slot) -> TConstArrayView<int32>
        {
            if (const auto* Family = Families.Find(Slot)) return *Family;
            return {&Slot,1};
        };
        const auto Present = [&](int32 Slot, int32 Group)
        {
            if (!Scene.IsValidIndex(Slot) || Scene[Slot].GroupId != Group) return false;
            return Group ? Model.Rows.Contains(Slot) && !Model[Slot].bRemoved : Model[Slot].Fixed();
        };
        // 只读现场的原始单向边，避免新写入的边再次参与分配。原件保留旧槽位和断裂历史。
        TArray<FGHBrokenFace> Cuts;
        for (const int32 Upper : Owners)
        {
            const auto& Old = Scene[Upper];
            if (!Present(Upper,Old.GroupId)) continue;
            for (int32 K = 0; K < Old.SupportCount(); ++K)
            {
                const int32 Id = Old.SupportAt(K);
                const int32 Lower = Grid.FindSlot(Id);
                if (!Present(Lower,Old.GroupId)) continue;
                for (const int32 A : Fragments(Upper))
                for (const int32 B : Fragments(Lower))
                {
                    if (A == Upper && B == Lower) continue;
                    if (!Module::SplitContact(Model[B],Model[A],Old,Id,Cuts)) continue;
                    auto& Owner = Model.Write(A);
                    const auto& Base = Model[B];
                    if (!Owner.HostId) Owner.HostId = Base.Id;
                    else if (!Owner.LinkId) Owner.LinkId = Base.Id;
                    else Owner.ExtraSupports.Add(Base.Id);
                    if (Old.BrokenSupports.Contains(Id)) Owner.BrokenSupports.Add(Base.Id);
                    if (Cuts.Num() > FGHBrokenFace::MaxFaces - Owner.BrokenFaces.Num()) return false;
                    Owner.BrokenFaces.Append(Cuts);
                }
            }
        }
        return true;
    }

    bool FStockModel::Prepare(const FBuildingGrid& Grid)
    {
        const auto& Model = *this;
        const auto& Slots = Edit.Changed;
        const auto& Parts = Edit.Pending;
        if (Slots.IsEmpty() || Slots.Num() != Parts.Num()) return false;
        Rows.Reserve(Slots.Num());
        int32 Next = Scene.Num();
        bool bReanchored = false;
        for (int32 I = 0; I < Slots.Num(); ++I)
        {
            const int32 Slot = Slots[I];
            if (Scene.IsValidIndex(Slot))
            {
                if (Scene[Slot].Id != Parts[I].Id) return false;
                bReanchored |= Scene[Slot].FloorId != Parts[I].FloorId;
            }
            else
            {
                if (Slot != Next || Parts[I].Id <= (Next ? Model[Next-1].Id : 0)) return false;
                ++Next;
            }
            Rows.Add(Slot,I);
        }
        if (Rows.Num() != Slots.Num()) return false;
        if (bReanchored)
        {
            // 换基准时，未编辑的历史成员也不能失去原坐标系。
            TMap<int32,int32> AddedSlots;
            for (int32 I = Scene.Num(); I < Next; ++I) AddedSlots.Add(Model[I].Id,I);
            for (int32 I : Slots)
            {
                const auto& P = Model[I];
                const int32 Root = AddedSlots.FindRef(P.FloorId,Grid.FindSlot(P.FloorId));
                if (Root == INDEX_NONE || !Model[Root].GroundModule() || !Model[Root].Floor.Equals(P.Floor))
                    return false;
                if (Scene.IsValidIndex(I) && Scene[I].GroundModule() && !P.GroundModule() &&
                    !Grid.AllOnFloor(P.Id,[&](int32 J) { return Model[J].FloorId != P.Id; })) return false;
            }
        }
        if (!ReassignJoints(*this,Grid)) return false;
        return Edit.ContactIds.IsEmpty() || Relink(Grid);
    }

    void FStockModel::Order(TConstArrayView<int32> Members, TArray<TArray<int32>>& Groups)
    {
        auto& Slots = Edit.Changed;
        // Members 已排序。按同一顺序排列变更，槽位、构件和反查表始终一一对应。
        int32 Row = 0;
        for (int32 Slot : Members)
        {
            auto* Current = Rows.Find(Slot);
            if (!Current) continue;
            if (*Current != Row)
            {
                const int32 Other = *Current;
                Rows.FindChecked(Slots[Row]) = Other;
                *Current = Row;
                Slots.Swap(Row,Other);
                Edit.Pending.Swap(Row,Other);
            }
            ++Row;
        }
        for (auto& Group : Groups)
            for (int32& Slot : Group) Slot = Rows.FindChecked(Slot);
    }

    bool FStockModel::Relink(const FBuildingGrid& Grid)
    {
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage ContactTime(&Baseline::FSample::Contacts);
#endif
        TSet<int32> Candidates;
        TSet<FIntVector> Visited;
        // 旧接头可能已不在新包围盒内。反向引用还包括历史件持有的断口。
        const auto Include = [&](const FPiece& P)
        {
            for (int32 K = 0; K < P.SupportCount(); ++K)
            {
                const int32 I = Grid.FindSlot(P.SupportAt(K));
                if (I != INDEX_NONE) Candidates.Add(I);
            }
            if (P.Fixed()) Grid.CollectCells(P.WorldBounds().ExpandBy(Module::ContactToleranceCm),Visited,Candidates);
        };
        for (int32 N = 0; N < Edit.Pending.Num(); ++N)
        {
            const auto& P = Edit.Pending[N];
            if (!Edit.ContactIds.Contains(P.Id)) continue;
            const int32 I = Edit.Changed[N];
            Candidates.Add(I);
            if (Scene.IsValidIndex(I))
            {
                Include(Scene[I]);
                Grid.CollectUppers(P.Id,Candidates);
            }
            Include(P);
        }
        auto Slots = Candidates.Array();
        Slots.Sort();
#if WITH_DEV_AUTOMATION_TESTS
        ContactTime.Stop();
#endif
        return Relink(Slots);
    }

    bool FStockModel::Relink(TConstArrayView<int32> Slots)
    {
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage ContactTime(&Baseline::FSample::Contacts);
#endif
        return Rebuild(*this,Slots.Num(),Slots.GetData(),Edit.ContactIds,Edit.bRejectDuplicate,
            [&](int32 I) -> FPiece& { return Write(I); });
    }
}
