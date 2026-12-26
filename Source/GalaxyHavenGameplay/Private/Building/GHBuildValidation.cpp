#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHStockSolid.h"
#include "Building/GHShapeBounds.h"

namespace GH::Building::Validation
{
    bool ValidPlacement(const FPiece& P)
    {
        if (P.Kind != EPart::Module || P.Id <= 0 || P.FloorId <= 0 ||
            !Module::ValidSpec(P.Spec) || P.Rotation >= 24 || P.Twist.ContainsNaN() || !P.Twist.IsNormalized() ||
            !P.Floor.IsValid() || !P.Floor.GetScale3D().Equals(FVector::OneVector) ||
            P.LocalCm.GetMin() < MIN_int32+1024 || P.LocalCm.GetMax() > MAX_int32-1024 ||
            P.SubCm.ContainsNaN() || P.SubCm.GetAbsMax() > .5+UE_DOUBLE_SMALL_NUMBER ||
            !P.Drill.Valid() || (P.Fixed() && !P.Drill.Remaining)) return false;
        if (!P.Drill.Edited()) return true;
        const auto Bounds = Module::Solid::Bounds(P.Spec).ExpandBy(Module::ContactToleranceCm);
        for (int32 I = 0; I < P.Drill.Boxes.Num(); ++I)
        {
            const auto& Box = P.Drill.Boxes[I];
            if (!Bounds.IsInsideOrOn(Box.Min) || !Bounds.IsInsideOrOn(Box.Max)) return false;
            for (int32 J = 0; J < I; ++J)
            {
                const FBox Overlap = Box.Overlap(P.Drill.Boxes[J]);
                if (Overlap.IsValid && Overlap.GetSize().GetMin() > UE_DOUBLE_SMALL_NUMBER) return false;
            }
        }
        return FMath::IsNearlyEqual(Module::VolumeCm3(P)/(400.*Module::SpanCm(P.Spec)),
            double(P.Drill.Remaining),1.e-6);
    }

    bool Overlaps(const FPiece& A, const FPiece& B, double Skin)
    {
        return A.Kind == EPart::Module && B.Kind == EPart::Module && Module::Solid::Intersects(A,B);
    }

    bool IsDuplicate(const FPiece& A, const FPiece& B)
    {
        constexpr double Tolerance = Module::ContactToleranceCm;
        if (A.Kind != EPart::Module || B.Kind != EPart::Module ||
            !FMath::IsNearlyEqual(Module::SpanCm(A.Spec),Module::SpanCm(B.Spec),Tolerance)) return false;
        const auto Left = A.Pose(), Right = B.Pose();
        if (!Left.GetLocation().Equals(Right.GetLocation(),Tolerance)) return false;

        // 两件等长等截面，在第一件的局部坐标中比较包围盒。反向、方截面转 90°、
        // 换材质或换用另一种毛坯都不能重复占用同一位置。钻损不改变安装位置。
        const auto Relative = Left.GetRotation().Inverse()*Right.GetRotation();
        const auto Projected = Module::Solid::Bounds(B.Spec).TransformBy(FTransform(Relative));
        return Projected.GetExtent().Equals(A.Extent(),Tolerance);
    }

    static FBox CenterBox(const FPiece& P)
    {
        return FBox::BuildAABB(P.Pose().GetLocation(),FVector(Module::ContactToleranceCm));
    }

    static FShapeBounds IndexCenters(TConstArrayView<FPiece> Parts)
    {
        TArray<FBox> Boxes;
        Boxes.Reserve(Parts.Num());
        for (const auto& P : Parts) Boxes.Add(CenterBox(P));
        return FShapeBounds(MoveTemp(Boxes));
    }

    // 中心索引只筛候选，旋转、尺寸和位置的判定与普通放置完全一致。
    static int32 MatchIndex(const FPiece& P, TConstArrayView<FPiece> Parts,
        const FShapeBounds& Index, int32 Before = MAX_int32)
    {
        FShapeBounds::FHits Hits;
        Index.Find(CenterBox(P),Hits,Before);
        for (int32 I : Hits)
            if (IsDuplicate(P,Parts[I])) return I;
        return INDEX_NONE;
    }

    TArray<const FPiece*> MatchExisting(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added,
        const FBuildingGrid* Grid)
    {
        TArray<const FPiece*> Matches;
        Matches.Init(nullptr,Added.Num());
        if (Existing.IsEmpty() || Added.IsEmpty()) return Matches;
        const auto Index = IndexCenters(Added);
        FBuildingGrid::Visit(Grid,Existing,Index.GetRegion(),[&](const FPiece& P)
        {
            const int32 I = MatchIndex(P,Added,Index);
            if (I != INDEX_NONE && !Matches[I]) Matches[I] = &P;
        });
        return Matches;
    }

    bool HasDuplicate(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added, int32* Rejected)
    {
        if (Added.IsEmpty()) return false;
        if (Added.Num() == 1)
        {
            for (const auto& P : Existing)
                if (P.Fixed() && IsDuplicate(P,Added[0]))
                {
                    if (Rejected) *Rejected = Added[0].Id;
                    return true;
                }
            return false;
        }
        const auto Index = IndexCenters(Added);
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            if (MatchIndex(Added[I],Added,Index,I) == INDEX_NONE) continue;
            if (Rejected) *Rejected = Added[I].Id;
            return true;
        }
        for (const auto& P : Existing)
        {
            if (!P.Fixed()) continue;
            const int32 I = MatchIndex(P,Added,Index);
            if (I == INDEX_NONE) continue;
            if (Rejected) *Rejected = Added[I].Id;
            return true;
        }
        return false;
    }

    EPlacement CheckBatch(TArray<FPiece> Model, const TArray<FPiece>& Added,
        const FGHBuildTuning& Settings, FLoadRules Rules, int32& Rejected, TSet<int32>* Unsupported)
    {
        Rejected = 0;
        if (Added.IsEmpty()) return EPlacement::NoChange;
        const int32 First = Model.Num();
        Model.Reserve(First+Added.Num());
        FSupportIndex Supports;
        for (int32 I = 0; I < First; ++I) Supports.Add(Model[I],I);
        TArray<int32> Changed;
        Changed.Reserve(Added.Num());
        for (const auto& P : Added)
        {
            if (!P.Fixed() || Supports.Find(P.Id) != INDEX_NONE || !ValidPlacement(P))
            {
                Rejected = P.Id;
                return EPlacement::Invalid;
            }
            const int32 I = Model.Add(P);
            Supports.Add(Model[I],I);
            Changed.Add(P.Id);
        }
        if (HasDuplicate(TConstArrayView<FPiece>(Model.GetData(),First),Added,&Rejected))
            return EPlacement::Occupied;
        // 先核实调用者已指定的接面。自动补边不能顺便把伪造或重复支点修成合法输入。
        for (int32 I = First; I < Model.Num(); ++I)
        {
            const auto& P = Model[I];
            if (Supports.Gather(P).Num() != P.SupportCount())
            {
                Rejected = P.Id;
                return EPlacement::NeedSupport;
            }
        }
        TArray<int32> Updated;
        RebuildContacts(Model,Changed,Updated);
        // 新增或移位不可引发过载，拆除和截短仍由 CheckCut 独立处理坍塌风险。
        const auto Status = CheckLoad(Model,Rules,Rejected,Unsupported);
        return Status == EPlacement::Ready && Rejected > 0 ? EPlacement::Overload : Status;
    }
}
