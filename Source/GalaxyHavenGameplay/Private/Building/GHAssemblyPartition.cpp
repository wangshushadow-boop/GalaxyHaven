#include "Building/GHAssemblyPartition.h"
#include "Misc/Crc.h"

namespace GH::Building::Blueprint
{
    static void Remap(FPiece& P, const TMap<int32,int32>& Ids)
    {
        for (int32* Id : {&P.Id, &P.FloorId, &P.HostId, &P.LinkId, &P.WallId})
            if (const int32* Next = Ids.Find(*Id)) *Id = *Next;
    }

    EPlacement SelectPartition(FConstructionPlan& Plan, int32 PieceBudget, int32 RootBudget,
        TFunctionRef<bool(const FPiece&)> Accessible)
    {
        if (Plan.Added.IsEmpty()) return EPlacement::NoChange;
        if (PieceBudget < 1 || RootBudget < 1 || Plan.Built.Num() > MaxDesignParts) return EPlacement::Limit;
        TSet<int32> Missing, Roots;
        for (const auto& P : Plan.Added) Missing.Add(P.Id);
        TMap<int32,int32> Next;
        TArray<FPiece> Selected;
        const int32 First = Plan.Added[0].Id;
        for (int32 I = 0; I < Plan.Built.Num(); ++I)
        {
            const auto& P = Plan.Built[I];
            if (!Missing.Contains(P.Id)) continue;
            bool bReady = Selected.Num() < PieceBudget &&
                (Roots.Num() < RootBudget || Roots.Contains(P.FloorId)) &&
                (P.Id == P.FloorId || !Missing.Contains(P.FloorId)) &&
                !Missing.Contains(P.HostId) && !Missing.Contains(P.LinkId);
            // 跨在多根柱、梁上的构件在全部候选支点齐备后才尝试。最终仍做独立的整区结构验算。
            if (bReady && (P.Kind == EPart::Beam || IsDeck(P.Kind) || P.Kind == EPart::Roof))
                bReady = !Plan.Added.ContainsByPredicate([&](const FPiece& Lower)
                    { return Missing.Contains(Lower.Id) && Lower.Supports(P); });
            if (bReady && Accessible(P))
            {
                Roots.Add(P.FloorId);
                Missing.Remove(P.Id);
                Next.Add(P.Id,First + Selected.Num());
                Selected.Add(P);
            }
            else
            {
                if (!Plan.Problem) Plan.Problem = I + 1;
                Next.Add(P.Id,-(I+1));
            }
        }
        if (Selected.IsEmpty())
        {
            Plan.Added.Reset();
            return EPlacement::TooFar;
        }
        Plan.Problem = 0;
        Plan.Deferred = Missing.Num();
        for (auto& P : Selected) Remap(P,Next);
        for (auto& P : Plan.Built) Remap(P,Next);
        Plan.Added = MoveTemp(Selected);
        return EPlacement::Ready;
    }

    uint32 PartitionDigest(const FConstructionPlan& Plan)
    {
        // 两端各自求出的当前分区可能因角色位置而不同。比对成员位置，不接受客户端指定的清单。
        uint32 Digest = 0;
        int32 J = 0;
        for (int32 I = 0; I < Plan.Built.Num() && J < Plan.Added.Num(); ++I)
        {
            if (Plan.Built[I].Id != Plan.Added[J].Id) continue;
            Digest = FCrc::MemCrc32(&I,sizeof(I),Digest);
            ++J;
        }
        return Digest;
    }
}
