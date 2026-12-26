#include "Building/GHSupportIndex.h"
#include "Algo/Unique.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHShapeBounds.h"
#include "Building/GHStockSolid.h"

namespace GH::Building
{
    bool RebuildContacts(TArray<FPiece>& Model, TConstArrayView<int32> ChangedIds, TArray<int32>& UpdatedIndices,
        bool bRejectDuplicate)
    {
        UpdatedIndices.Reset();
        if (ChangedIds.IsEmpty()) return true;
        TSet<int32> Changed;
        for (const int32 Id : ChangedIds) Changed.Add(Id);
        // 只有改动件可能产生新接头。用它们建树，旧结构只查询一次，不重建整座建筑的树。
        TArray<int32> Edited, Fractured;
        TMap<int32,int32> ById;
        ById.Reserve(Model.Num());
        TArray<FBox> Boxes;
        Boxes.Reserve(Changed.Num());
        for (int32 I = 0; I < Model.Num(); ++I)
        {
            const auto& P = Model[I];
            if (P.Kind != EPart::Module) continue;
            ById.Add(P.Id,I);
            if (!P.BrokenFaces.IsEmpty()) Fractured.Add(I);
            if (!P.Fixed() || !Changed.Contains(P.Id)) continue;
            Edited.Add(I);
            Boxes.Add(Module::Solid::Bounds(P.Spec).TransformBy(P.Pose()).ExpandBy(Module::ContactToleranceCm));
        }
        const Validation::FShapeBounds Bounds(MoveTemp(Boxes));
        Validation::FShapeBounds::FHits Hits;
        struct FDelta
        {
            TArray<int32> Add, Remove;
        };
        TMap<int32,FDelta> Deltas;
        for (int32 Index = 0; Index < Model.Num(); ++Index)
        {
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
                Module::FContactGroups Groups;
                Module::ContactGroups(P,Owner,Groups);
                // 钻损只使旧边不传力。截短将整个原接面移走后才删除其身份。
                if (Groups.IsEmpty() && (P.Drill.Edited() || Owner.Drill.Edited()))
                {
                    auto Base = P, Original = Owner;
                    Base.Drill = Original.Drill = {};
                    Module::ContactGroups(Base,Original,Groups);
                }
                if (Groups.IsEmpty()) Deltas.FindOrAdd(Index).Remove.AddUnique(Other);
            }
            if (Edited.IsEmpty()) continue;
            Bounds.Find(Module::Solid::Bounds(Owner.Spec).TransformBy(Owner.Pose()),Hits);
            for (const int32 J : Hits)
            {
                int32 A = Edited[J], B = Index;
                if (A == B || (bChanged && A > B)) continue;
                const auto& P = Model[A];
                const auto& Q = Model[B];
                // 服务端提交和客户端接收共用同一查重规则，部分穿插继续建立接头。
                if (bRejectDuplicate && Validation::IsDuplicate(P,Q)) return false;
                if (P.BrokenSupports.Contains(Q.Id) || Q.BrokenSupports.Contains(P.Id)) continue;
                // 已有单向边由持有者沿旧边检查。只有补边或更换持有者时才需要再查有效接面。
                const bool bDirect = P.ReferencesSupport(Q.Id), bReverse = Q.ReferencesSupport(P.Id);
                const bool bSwap = P.GroundModule() != Q.GroundModule() ? P.GroundModule() :
                    bDirect != bReverse ? bReverse : P.Id < Q.Id;
                if (bDirect != bReverse && bSwap == bReverse) continue;
                int32 Direction;
                FVector Local;
                if (!Module::ContactFace(Q,P,Local,Direction)) continue;
                if (bSwap) Swap(A,B);
                if (Model[B].ReferencesSupport(Model[A].Id))
                    Deltas.FindOrAdd(B).Remove.AddUnique(Model[A].Id);
                if (!Model[A].ReferencesSupport(Model[B].Id))
                    Deltas.FindOrAdd(A).Add.Add(Model[B].Id);
            }
        }
        for (auto& Pair : Deltas)
        {
            auto& P = Model[Pair.Key];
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
            UpdatedIndices.Add(Pair.Key);
        }
        // 整对接面仍有连接时，截短仍可能切掉其中一个断口。下件改变也要发布断口持有者。
        for (int32 I : Fractured)
        {
            auto& Owner = Model[I];
            for (int32 K = 0; K < Owner.BrokenFaces.Num(); ++K)
            {
                auto& Face = Owner.BrokenFaces[K];
                if (!Changed.Contains(Owner.Id) && !Changed.Contains(Face.LowerId)) continue;
                const auto* J = ById.Find(Face.LowerId);
                if (!J) continue;
                const auto Before = Face;
                if (!Module::ClipBrokenFace(Model[*J],Owner,Face) ||
                    Owner.BrokenFaces.Find(Face) != K)
                    Owner.BrokenFaces.RemoveAt(K--,1,EAllowShrinking::No);
                else if (Before == Face) continue;
                UpdatedIndices.Add(I);
            }
        }
        UpdatedIndices.Sort();
        UpdatedIndices.SetNum(Algo::Unique(UpdatedIndices),EAllowShrinking::No);
        return true;
    }

    void FSupportIndex::Add(const FPiece& Part, int32 Index)
    {
        check(Parts.Num() == Index);
        Parts.Add(&Part);
        ById.Add(Part.Id,Index);
    }

    int32 FSupportIndex::Find(int32 Id) const
    {
        const auto* Index = ById.Find(Id);
        return Index ? *Index : INDEX_NONE;
    }

    FSupportIndex::FIndices FSupportIndex::Gather(const FPiece& Upper) const
    {
        FIndices Result;
        for (int32 I = 0; I < Upper.SupportCount(); ++I)
        {
            const int32 Index = Find(Upper.SupportAt(I));
            if (Index == INDEX_NONE) continue;
            const auto& Lower = *Parts[Index];
            if (Lower.Id != Upper.Id && Lower.Fixed() && Module::Supports(Lower,Upper)) Result.AddUnique(Index);
        }
        Result.Sort();
        return Result;
    }
}
