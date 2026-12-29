#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"

namespace GH::Building::Blueprint
{
    bool Orient(FPiece& P,const FTransform& Pose,FQuat Rotation,bool bMirror)
    {
        const auto Placed = gametools::building::transform_pose(
            Module::ReadPose(Pose.GetLocation(),Pose.GetRotation()),
            Module::ReadPose(FVector::ZeroVector,Rotation),bMirror);
        if (!Placed || !Module::SetCenter(P,FromAxes(Placed->center))) return false;
        // 镜像姿态保留右手坐标系，局部切口也要沿 Y 轴反射。
        if (bMirror) P.MirrorY();
        P.Floor = FTransform::Identity;
        P.Rotation = 0;
        const auto& Q = Placed->rotation;
        P.Twist = FQuat(Q[0],Q[1],Q[2],Q[3]).GetNormalized();
        return true;
    }

    // 展开稿的基准转角已归零。更换地脚只改变局部坐标，保持世界姿态。
    bool RebaseDraft(FPiece& P,const FTransform& Floor)
    {
        const auto Pose = P.Pose();
        P.Floor = Floor;
        P.Twist = (Floor.GetRotation().Inverse()*Pose.GetRotation()).GetNormalized();
        return Module::SetCenter(P,Floor.InverseTransformPosition(Pose.GetLocation()));
    }

    EPlacement Expand(const TArray<FPiece>& Parts,const FPlacement& Placement,
        const FPiece& Anchor,FConstructionPlan& Out,const TMap<int32,int32>* Refit,const FBuildingGrid* Grid,
        const FPendingParts* Accepted)
    {
        Out = {};
        const auto& Design = Placement.Design;
        const bool bOriginal = Placement.Fitted.IsEmpty();
        const auto Items = bOriginal ? MakeArrayView(Design.Parts) : Placement.Fitted;
        if (!Anchor.Floor.IsValid() || (Refit && !Grid) || Items.Num() != Design.Parts.Num())
            return EPlacement::Invalid;
        std::optional<Assembly::Rules::AssemblyIndex> LocalGroups;
        if (!Placement.Layout)
        {
            if (!Design.CanPlace() || !Assembly::ValidGroupData(Design)) return EPlacement::Invalid;
            LocalGroups = Assembly::Rules::index_assembly(Assembly::ReadGroups(Design),Assembly::Limits);
            if (!LocalGroups) return EPlacement::Invalid;
        }
        const auto& Groups = Placement.Layout ? *Placement.Layout->Groups : *LocalGroups;
        const auto& Tail = Accepted && !Accepted->Parts.IsEmpty() ? Accepted->Parts : Parts;
        const int32 Last = Tail.IsEmpty() ? 0 : Tail.Last().Id;
        if (Design.Parts.Num()>Construction::MaxPieces) return EPlacement::Limit;
        // 以落点所在的基准平面组织坐标。每件与地形的接触在展开后单独计算。
        const bool bOnWorld = !Anchor.Id;
        int32 BaseId = Anchor.FloorId;
        auto& Expanded = Out.BlueprintDraft;
        Expanded.Reserve(Design.Parts.Num());
        int32 Remaining = Construction::MaxPieces;
        for (const auto& Item : Items)
        {
            Remaining -= Item.BoxCount();
            if (Remaining < 0) return EPlacement::Limit;
            if (!Item.Intact() || !Item.BoxCount() || (!Placement.Layout && !Item.ValidGeometry()))
                return EPlacement::Invalid;
            const auto Local = Placement.Layout && bOriginal ?
                Placement.Layout->Members[Expanded.Num()].Pose : Item.Pose();
            const auto Center = Local.GetLocation()+Placement.Shift;
            auto& P = Expanded.Add_GetRef(Item);
            P.Id = Expanded.Num();
            P.Floor = Anchor.Floor;
            P.Rotation = 0;
            P.Twist = Local.GetRotation().GetNormalized();
            P.HostId = P.LinkId = 0;
            P.ExtraSupports.Reset();
            P.Body.Reset();
            if (!P.Fixed() || !Module::ValidSpec(P.Spec) || !Module::SetCenter(P,Center))
                return EPlacement::Invalid;
            // 设计可以包含任意相对偏移。先校验展开后的各件中心，再查询现场、请求区块。
            if (Placement.Area && !Placement.Area->Contains(P.Pose().GetLocation())) return EPlacement::TooFar;
            P.FloorId = bOnWorld && FMath::Abs(Center.Z+Module::SolidBounds(P).Min.Z)<.01 ? P.Id : 0;
        }

        TArray<FBox> Bounds;
        const auto* Nearby = Placement.Layout ? Placement.Layout->Neighbors(Expanded,Placement.bMirror,Bounds) : nullptr;
        // 原位改造另有选区内的移动和回收规则。复制时只复用现场实体，不改它的身份、分组或损伤。
        TArray<const FPiece*> Matches;
        const FPiece* SharedBase = nullptr;
        if (!Refit && !Tail.IsEmpty())
        {
            Matches = Validation::MatchExisting(Parts,Expanded,Grid,Accepted,Nearby);
            if (Matches.Num() != Expanded.Num()) return EPlacement::Occupied;
            for (int32 I = 0; I < Matches.Num(); ++I)
            {
                const auto* Old = Matches[I];
                if (!Old) continue;
                if (!SharedBase && Expanded[I].GroundModule()) SharedBase = Old;
                ++Out.ReusedCount;
                const int32 Ref = Construction::PreviewId(Parts,Old->Id);
                Out.ReuseDigest = HashCombineFast(Out.ReuseDigest,HashCombineFast(GetTypeHash(I+1),GetTypeHash(Ref)));
            }
            if (Out.ReusedCount == Expanded.Num()) return EPlacement::NoChange;
        }

        // 先按原设计序号分配组路径，再移除复用项，为新增件连续编号并重建接点。
        if (Last > MAX_int32-(Expanded.Num()-Out.ReusedCount)) return EPlacement::Limit;
        if (!Refit) WritePaths(Groups,Last+1,Expanded);
        if (Out.ReusedCount)
            Expanded.RemoveAll([&](const FPiece& P) { return Matches[P.Id-1] != nullptr; });
        for (int32 I = 0; I < Expanded.Num(); ++I)
        {
            auto& P = Expanded[I];
            P.Id = Last+I+1;
            if (P.FloorId)
            {
                P.FloorId = P.Id;
                if (!BaseId) BaseId = P.Id;
            }
        }
        // 若整个底层都已存在，沿用旧坐标系表达新增件的世界姿态。实际承重仍按实体接触计算。
        if (!BaseId && SharedBase)
        {
            BaseId = SharedBase->FloorId;
            for (auto& P : Expanded)
                if (!RebaseDraft(P,SharedBase->Floor)) return EPlacement::Limit;
        }
        // 部分复用会压紧下标，还可能换基准。按剩下的新件重新取邻接，旧件按现场实体精查。
        if (Out.ReusedCount) Nearby = nullptr;
        Module::AutoLinkBatch(Parts,Expanded,Grid,Refit,Accepted,Nearby,Bounds);
        if (!BaseId && Refit)
        {
            // 整个选区抬离地面时，按实际实面取选区外的支座。接点按编号排序，旧件总在新件前。
            const auto* Member = Expanded.FindByPredicate([Last](const FPiece& P)
                { return P.HostId > 0 && P.HostId <= Last; });
            if (Member)
            {
                const int32 Support = Grid->FindSlot(Member->HostId);
                if (Support != INDEX_NONE && Parts[Support].Fixed()) BaseId = Parts[Support].FloorId;
            }
        }
        if (!BaseId) return EPlacement::NeedSupport;
        for (auto& P : Expanded)
            if (!P.FloorId) P.FloorId = BaseId;
        if (!Refit) Out.Added = MoveTemp(Expanded);
        return EPlacement::Ready;
    }
}

GH::Building::EPlacement GH::Building::PlanBlueprint(const UWorld& World,const TArray<FPiece>& Parts,
    const Blueprint::FPlacement& Placement,const FPiece& Anchor,FConstructionPlan& Out,const FBuildingGrid* Grid,
    const FPendingParts* Accepted)
{
    const auto Expanded = Blueprint::Expand(Parts,Placement,Anchor,Out,nullptr,Grid,Accepted);
    if (Expanded!=EPlacement::Ready) return Expanded;
    // 展开已校验材质与规格，单组数量不会超出仓位容量。费用只按整组择料结果计算。
    static_assert(Construction::MaxPieces <= Stock::Capacity);
    const auto Settings = Tuning(World);
    FText* Hint = World.GetNetMode()==NM_Client ? &Out.OccupiedHint : nullptr;
    for (auto& P : Out.Added)
    {
        const auto Space = Validation::CheckSpace(World,Parts,P,Settings,{},Hint);
        if (Space!=EPlacement::Ready)
        {
            Out.Problem = P.Id;
            return Space;
        }
    }
    return Construction::CheckStructure(Parts,Out,LoadRules(World),false,Accepted);
}
