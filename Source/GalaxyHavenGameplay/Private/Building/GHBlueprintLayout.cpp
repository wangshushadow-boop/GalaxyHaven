#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHPartShape.h"
#include "HAL/PlatformMisc.h"

namespace GH::Building::Blueprint
{
    FLayout::FLayout(FBlueprintDesign&& Source) : Design(MoveTemp(Source))
    {
        Bytes = sizeof(*this) + Design.Parts.GetAllocatedSize() + Design.Groups.GetAllocatedSize();
        // 按原稿合并实际余盒。整组镜像只翻转局部 Y，放置朝向也不改变局部步幅。
        FBox Bounds(ForceInit);
        for (const auto& P : Design.Parts)
        {
            Bytes += P.ExtraSupports.GetAllocatedSize()+P.Drill.GetAllocatedSize();
            Bounds += P.SolidBoundsIn(P.Pose());
            BoxCount += P.BoxCount();
        }
        DragSize = Bounds.GetSize();
        for (const auto& G : Design.Groups) Bytes += G.Members.GetAllocatedSize();
#if WITH_DEV_AUTOMATION_TESTS
        if (FPlatformMisc::GetEnvironmentVariable(TEXT("GH_NO_BLUEPRINT_CACHE")) == TEXT("1")) return;
#endif
        Groups = Assembly::Rules::index_assembly(Assembly::ReadGroups(Design),Assembly::Limits);
        if (!Groups) return;
        Members.Reserve(Design.Parts.Num());
        for (const auto& P : Design.Parts) Members.Add(FMember{P.Pose(),P.Extent()});
        Bytes += Members.GetAllocatedSize() + Groups->reserved_bytes();
    }

    FPlacement::FPlacement(FLayout& Prepared)
        : Design(Prepared.Design), Layout(Prepared.Groups ? &Prepared : nullptr) {}

    FNeighborhood::FNeighborhood(std::vector<Aabb>&& Bounds) : Index(MoveTemp(Bounds))
    {
        std::vector<int32> Hits;
        const int32 Count = int32(Index.size());
        Ends.Reserve(Count+1);
        Ends.Add(0);
        for (int32 I = 0; I < Count; ++I)
        {
            Index.find(Index[I],Hits,I);
            // 密集穿插可能产生平方级候选。超过线性预算后按需查树。
            if (Pairs.Num()+int32(Hits.size()) > 16*Count)
            {
                Ends.Empty();
                Pairs.Empty();
                return;
            }
            if (!Hits.empty()) Pairs.Append(Hits.data(),int32(Hits.size()));
            Ends.Add(Pairs.Num());
        }
    }

    SIZE_T FNeighborhood::Bytes() const
    {
        return Index.reserved_bytes()+Ends.GetAllocatedSize()+Pairs.GetAllocatedSize();
    }

    TConstArrayView<int32> FNeighborhood::Previous(int32 I, std::vector<int32>& Scratch) const
    {
        if (!Ends.IsEmpty())
        {
            if (Ends[I] == Ends[I+1]) return {};
            return {Pairs.GetData()+Ends[I],Ends[I+1]-Ends[I]};
        }
        Index.find(Index[I],Scratch,I);
        return {Scratch.data(),int32(Scratch.size())};
    }

    bool FNeighborhood::Covers(TConstArrayView<FBox> Boxes, FVector Origin) const
    {
        if (Index.size() != size_t(Boxes.Num())) return false;
        for (int32 I = 0; I < Boxes.Num(); ++I)
        {
            const auto Query = Boxes[I].ExpandBy(Module::ContactToleranceCm).ShiftBy(-Origin);
            if (!ToBox(Index[I]).IsInsideOrOn(Query)) return false;
        }
        return true;
    }

    const FNeighborhood* FLayout::Neighbors(TConstArrayView<FPiece> Parts, bool bMirror, TArray<FBox>& Boxes)
    {
        if (!SpatialBudget || Parts.Num() < 2) return nullptr;
        Boxes.Reset(Parts.Num());
        for (const auto& Part : Parts) Boxes.Add(Part.WorldBounds());
        const auto Origin = Parts[0].Pose().GetLocation();
        // 逐件确认实际范围仍被覆盖，镜像、旋转和浮点舍入都不能漏掉新邻件。
        const bool bHit = Nearby && bMirrored == bMirror && Nearby->Covers(Boxes,Origin);
        if (!bHit)
        {
            std::vector<Aabb> Bounds;
            Bounds.reserve(Boxes.Num());
            for (const auto& Box : Boxes)
                Bounds.push_back(ToAabb(Box.ExpandBy(Module::ContactToleranceCm).ShiftBy(-Origin))
                    .expanded(Module::ContactToleranceCm));
            Nearby.Emplace(MoveTemp(Bounds));
            bMirrored = bMirror;
        }
        const SIZE_T Used = SpatialBytes();
#if WITH_DEV_AUTOMATION_TESTS
        if (auto* Sample = Baseline::FSample::Current)
        {
            if (bHit) ++Sample->LayoutHits;
            else ++Sample->LayoutBuilds;
            Sample->LayoutDiscarded += Used > SpatialBudget;
            Sample->LayoutBytes = FMath::Max(Sample->LayoutBytes,int64(Bytes+Used));
        }
#endif
        if (Used > SpatialBudget)
        {
            Nearby.Reset();
            SpatialBudget = 0;
            return nullptr;
        }
        return &Nearby.GetValue();
    }
}
