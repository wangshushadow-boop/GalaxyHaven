#include "Building/GHBuildValidation.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHPartShape.h"
#include "GameToolsSpace.h"

namespace GH::Building::Validation
{
    bool ValidPlacement(const FPieceState& P)
    {
        if (P.Kind != EPart::Module || P.Id <= 0 || P.FloorId <= 0 ||
            P.Rotation >= 24 || P.Twist.ContainsNaN() || !P.Twist.IsNormalized() ||
            !P.Floor.IsValid() || !P.Floor.GetScale3D().Equals(FVector::OneVector) ||
            P.LocalCm.GetMin() < MIN_int32+1024 || P.LocalCm.GetMax() > MAX_int32-1024 ||
            P.SubCm.ContainsNaN() || P.SubCm.GetAbsMax() > .5+UE_DOUBLE_SMALL_NUMBER ||
            (!P.bRemoved && !P.GroupId && !P.BoxCount())) return false;
        return P.ValidGeometry();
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
        const auto Projected = B.StockBounds().TransformBy(FTransform(Relative));
        return Projected.GetExtent().Equals(A.Extent(),Tolerance);
    }

    static Aabb CenterBox(const FPiece& P, FVector Origin = FVector::ZeroVector)
    {
        const auto Center = P.Pose().GetLocation();
        return ToAabb(FBox(Center,Center).ExpandBy(Module::ContactToleranceCm).ShiftBy(-Origin));
    }

    static AabbIndex IndexCenters(TConstArrayView<FPiece> Parts)
    {
        std::vector<Aabb> Boxes;
        Boxes.reserve(Parts.Num());
        for (const auto& P : Parts) Boxes.push_back(CenterBox(P));
        return AabbIndex(MoveTemp(Boxes));
    }

    // 中心索引只筛候选，旋转、尺寸和位置的判定与普通放置完全一致。
    static int32 MatchIndex(const FPiece& P, TConstArrayView<FPiece> Parts,
        const AabbIndex& Index, std::vector<int32>& Hits, int32 Self = INDEX_NONE,
        FVector Origin = FVector::ZeroVector)
    {
        if (Self == INDEX_NONE) Index.find(CenterBox(P,Origin),Hits);
        else Index.find(Index[Self],Hits,Self);
        for (int32 I : Hits)
            if (IsDuplicate(P,Parts[I])) return I;
        return INDEX_NONE;
    }

    TArray<const FPiece*> MatchExisting(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added,
        const FBuildingGrid* Grid, const FPendingParts* Accepted, const Blueprint::FNeighborhood* Cached)
    {
        TArray<const FPiece*> Matches;
        Matches.Init(nullptr,Added.Num());
        if ((Existing.IsEmpty() && !Accepted) || Added.IsEmpty()) return Matches;
        std::optional<AabbIndex> Centers;
        FVector Origin = FVector::ZeroVector;
        FBox Region(ForceInit);
        if (Cached)
        {
            Origin = Added[0].Pose().GetLocation();
            for (const auto& P : Added) Region += P.Pose().GetLocation();
            Region = Region.ExpandBy(Module::ContactToleranceCm);
        }
        else
        {
            Centers.emplace(IndexCenters(Added));
            Region = ToBox(Centers->region());
        }
        const auto& Index = Cached ? Cached->Index : *Centers;
        std::vector<int32> Hits;
        FBuildingGrid::Visit(Grid,Existing,Region,[&](const FPiece& P)
        {
            const int32 I = MatchIndex(P,Added,Index,Hits,INDEX_NONE,Origin);
            if (I != INDEX_NONE && !Matches[I]) Matches[I] = &P;
        },Accepted);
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
        std::vector<int32> Hits;
        for (int32 I = 1; I < Added.Num(); ++I)
        {
            if (MatchIndex(Added[I],Added,Index,Hits,I) == INDEX_NONE) continue;
            if (Rejected) *Rejected = Added[I].Id;
            return true;
        }
        for (const auto& P : Existing)
        {
            if (!P.Fixed()) continue;
            const int32 I = MatchIndex(P,Added,Index,Hits);
            if (I == INDEX_NONE) continue;
            if (Rejected) *Rejected = Added[I].Id;
            return true;
        }
        return false;
    }

    EPlacement CheckBatch(TArray<FPiece> Model, const TArray<FPiece>& Added,
        FLoadRules Rules, int32& Rejected, TSet<int32>* Unsupported)
    {
        Rejected = 0;
        if (Added.IsEmpty()) return EPlacement::NoChange;
        const int32 First = Model.Num();
        Model.Reserve(First+Added.Num());
        TMap<int32,int32> ById;
        ById.Reserve(First+Added.Num());
        for (int32 I = 0; I < First; ++I) ById.Add(Model[I].Id,I);
        TArray<int32> Changed;
        Changed.Reserve(Added.Num());
        for (const auto& P : Added)
        {
            if (!P.Fixed() || ById.Contains(P.Id) || !ValidPlacement(P))
            {
                Rejected = P.Id;
                return EPlacement::Invalid;
            }
            ById.Add(P.Id,Model.Add(P));
            Changed.Add(P.Id);
        }
        if (HasDuplicate(TConstArrayView<FPiece>(Model.GetData(),First),Added,&Rejected))
            return EPlacement::Occupied;
        // 先核实调用者已指定的接面。自动补边不能顺便把伪造或重复支点修成合法输入。
        TSet<int32> Seen;
        for (const auto& P : Added)
        {
            Seen.Reset();
            for (int32 I = 0; I < P.SupportCount(); ++I)
            {
                const int32 Id = P.SupportAt(I);
                bool bDuplicate;
                Seen.Add(Id,&bDuplicate);
                const auto* Index = ById.Find(Id);
                if (!bDuplicate && Index && Model[*Index].Supports(P)) continue;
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
