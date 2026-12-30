#include "Building/GHBuildValidation.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"

namespace GH::Building::Validation
{
    bool ValidPose(const FPieceState& P, bool bBlueprint)
    {
        if (P.Kind != EPart::Module || P.Id <= 0 || P.Rotation >= 24 || !P.Twist.IsNormalized() ||
            !P.Floor.IsValid() || P.SubCm.ContainsNaN() || P.SubCm.GetAbsMax() > .5+UE_DOUBLE_SMALL_NUMBER) return false;
        // 蓝图允许没有现场地锚，但要求精确单位缩放。
        return bBlueprint ? P.Floor.GetScale3D().Equals(FVector::OneVector,0.) :
            P.FloorId > 0 && P.Floor.GetScale3D().Equals(FVector::OneVector);
    }

    bool ValidPlacement(const FPieceState& P, bool bBlueprint)
    {
        return ValidPose(P,bBlueprint) && !P.Twist.ContainsNaN() &&
            P.LocalCm.GetMin() >= MIN_int32+1024 && P.LocalCm.GetMax() <= MAX_int32-1024 &&
            (P.bRemoved || P.GroupId || P.BoxCount()) && P.ValidGeometry();
    }

    bool ValidStockEdit(const FPieceState& Old, const FPieceState& P, double EndTolerance)
    {
        return P.Rotation == Old.Rotation && P.Spec.Shape == Old.Spec.Shape &&
            P.Spec.Material == Old.Spec.Material && P.Spec.Finish == Old.Spec.Finish &&
            P.Spec.StartCm >= Old.Spec.StartCm && Module::EndCm(P.Spec) <= Module::EndCm(Old.Spec)+EndTolerance;
    }

    bool IsDuplicate(const FPiece& A, const FPiece& B)
    {
        constexpr double Tolerance = Module::ContactToleranceCm;
        if (!A.BoxCount() || !B.BoxCount() ||
            !FMath::IsNearlyEqual(Module::SpanCm(A.Spec),Module::SpanCm(B.Spec),Tolerance)) return false;
        const auto Left = A.Pose(), Right = B.Pose();
        if (!Left.GetLocation().Equals(Right.GetLocation(),Tolerance)) return false;

        // 先判定毛坯是否同位，保留不同安装位之间的穿插接头。
        const auto Relative = Left.GetRotation().Inverse()*Right.GetRotation();
        const auto Projected = B.StockBounds().TransformBy(FTransform(Relative));
        if (!Projected.GetExtent().Equals(A.Extent(),Tolerance)) return false;

        // 分片共用原安装位，只有实际余料重叠才重复占料。
        return (!A.Drill.Edited() && !B.Drill.Edited()) || Module::Solid::Intersects(A,B,Module::Solid::Epsilon);
    }

    static bool SameDesignAtPose(const FPiece& A, const FPiece& B)
    {
        const auto& Left = A.DesignShape();
        const auto& Right = B.DesignShape();
        if (!Left.Edited() || !Right.Edited()) return Left.Edited() == Right.Edited();
        const auto Into = A.Pose().GetRotation().Inverse()*B.Pose().GetRotation();
        return Left.Covers(Right,Into) && Right.Covers(Left,Into.Inverse());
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
            if (Matches.IsEmpty()) return;
            const int32 I = MatchIndex(P,Added,Index,Hits,INDEX_NONE,Origin);
            if (I == INDEX_NONE) return;
            if (Matches[I] || !SameDesignAtPose(P,Added[I])) Matches.Reset();
            else Matches[I] = &P;
        },Accepted);
        return Matches;
    }

    static bool FindDuplicate(int32 Count, auto ExistingAt, TConstArrayView<FPiece> Added, int32* Rejected)
    {
        if (Added.IsEmpty()) return false;
        std::optional<AabbIndex> Index;
        std::vector<int32> Hits;
        if (Added.Num() > 1)
        {
            Index.emplace(IndexCenters(Added));
            for (int32 I = 1; I < Added.Num(); ++I)
            {
                if (MatchIndex(Added[I],Added,*Index,Hits,I) == INDEX_NONE) continue;
                if (Rejected) *Rejected = Added[I].Id;
                return true;
            }
        }
        for (int32 N = 0; N < Count; ++N)
        {
            const auto& P = ExistingAt(N);
            if (!P.Fixed()) continue;
            const int32 I = Index ? MatchIndex(P,Added,*Index,Hits) : (IsDuplicate(P,Added[0]) ? 0 : INDEX_NONE);
            if (I == INDEX_NONE) continue;
            if (Rejected) *Rejected = Added[I].Id;
            return true;
        }
        return false;
    }

    bool HasDuplicate(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added, int32* Rejected)
    {
        return FindDuplicate(Existing.Num(),[&](int32 I) -> const FPiece& { return Existing[I]; },Added,Rejected);
    }

    EPlacement CheckBatch(const TArray<FPiece>& Existing, TConstArrayView<FPiece> Added,
        FLoadRules Rules, int32& Rejected)
    {
        FStructureEdit Edit;
        FStockModel Model{Existing,Edit,{},{},Added};
        TArray<int32> Members;
        Members.Reserve(Existing.Num()+Added.Num());
        for (int32 I = 0; I < Existing.Num(); ++I) Members.Add(I);
        return CheckBatch(Model,Members,Members,Rules,Rejected,nullptr);
    }

    EPlacement CheckBatch(FStockModel& Model, TArray<int32>& Members, TConstArrayView<int32> Nearby,
        FLoadRules Rules, int32& Rejected, TSet<int32>* Unsupported)
    {
        Rejected = 0;
        const auto Added = Model.Added;
        if (Added.IsEmpty()) return EPlacement::NoChange;
        const int32 First = Model.Scene.Num()+Model.Accepted.Num();
        TMap<int32,int32> ById;
        ById.Reserve(Nearby.Num()+Added.Num());
        for (int32 Slot : Nearby) ById.Add(Model.Source(Slot).Id,Slot);
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            const auto& P = Added[I];
            if (!P.Fixed() || ById.Contains(P.Id) || !ValidPlacement(P))
            {
                Rejected = P.Id;
                return EPlacement::Invalid;
            }
            ById.Add(P.Id,First+I);
            Model.Edit.ContactIds.Add(P.Id);
        }
        if (FindDuplicate(Nearby.Num(),[&](int32 I) -> const FPiece& { return Model.Source(Nearby[I]); },Added,&Rejected))
            return EPlacement::Occupied;
        // 先核实调用者已指定的接面。自动补边不能顺便把伪造或重复支点修成合法输入。
        for (const auto& P : Added)
        {
            if (ValidSupports(P,[&](int32 Id)
            {
                const auto* Index = ById.Find(Id);
                return Index && Model.Source(*Index).Supports(P);
            })) continue;
            Rejected = P.Id;
            return EPlacement::NeedSupport;
        }
        TArray<int32> Contacts;
        Contacts.Reserve(Nearby.Num()+Added.Num());
        Contacts.Append(Nearby);
        for (int32 I = 0; I < Added.Num(); ++I) Contacts.Add(First+I);
        if (!Model.Relink(Contacts)) return EPlacement::Occupied;
        Members.Append(Contacts.GetData()+Nearby.Num(),Added.Num());
        // 新增或移位不可引发过载，拆除和截短仍由 CheckCut 独立处理坍塌风险。
        const auto Status = Model.Inspect(Members,Rules,Rejected,Unsupported);
        return Status == EPlacement::Ready && Rejected > 0 ? EPlacement::Overload : Status;
    }
}
