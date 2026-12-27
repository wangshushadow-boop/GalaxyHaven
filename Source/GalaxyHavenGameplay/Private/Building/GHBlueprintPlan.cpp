#include "Building/GHBlueprintInternal.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"

namespace GH::Building::Blueprint
{
    void Orient(FPiece& P,const FTransform& Base,int32 Quarters,bool bMirror)
    {
        const auto Pose = P.Pose();
        auto Center = Pose.GetLocation();
        auto Facing = Pose.GetRotation();
        if (bMirror)
        {
            Center.Y *= -1.;
            Facing = FQuat(-Facing.X,Facing.Y,-Facing.Z,Facing.W);
        }
        const auto Spin = Module::Orientation(uint8((Quarters & 3)*6));
        P.Floor = Base;
        P.Rotation = 0;
        P.Twist = (Spin*Facing).GetNormalized();
        Module::SetCenter(P,Spin.RotateVector(Center));
    }

    // 展开稿的基准转角已归零。更换地脚只改变局部坐标，保持世界姿态。
    bool RebaseDraft(FPiece& P,const FTransform& Floor)
    {
        const auto Pose = P.Pose();
        P.Floor = Floor;
        P.Twist = (Floor.GetRotation().Inverse()*Pose.GetRotation()).GetNormalized();
        return Module::SetCenter(P,Floor.InverseTransformPosition(Pose.GetLocation()));
    }

    EPlacement Expand(const TArray<FPiece>& Parts,const FBlueprintDesign& Design,
        const FPiece& Anchor,FConstructionPlan& Out,const TMap<int32,int32>* Refit,const FBuildingGrid* Grid,
        const FPendingParts* Accepted)
    {
        Out = {};
        if (!Design.CanPlace() || !Anchor.Floor.IsValid() || !Assembly::ValidGroupData(Design) ||
            (Refit && !Grid)) return EPlacement::Invalid;
        const auto Groups = Assembly::Rules::index_assembly(Assembly::ReadGroups(Design), Assembly::Limits);
        if (!Groups) return EPlacement::Invalid;
        const auto& Tail = Accepted && !Accepted->Parts.IsEmpty() ? Accepted->Parts : Parts;
        const int32 Last = Tail.IsEmpty() ? 0 : Tail.Last().Id;
        if (Design.Parts.Num()>Construction::MaxPieces) return EPlacement::Limit;
        // 以落点所在的基准平面组织坐标。每件与地形的接触在展开后单独计算。
        const bool bOnWorld = !Anchor.Id;
        int32 BaseId = Anchor.FloorId;
        auto& Expanded = Out.BlueprintDraft;
        Expanded.Reserve(Design.Parts.Num());
        for (const auto& Item : Design.Parts)
        {
            auto& P = Expanded.Add_GetRef(Item);
            const auto Local = Item.Pose();
            P.Id = Expanded.Num();
            P.Floor = Anchor.Floor;
            P.Rotation = 0;
            P.Twist = Local.GetRotation().GetNormalized();
            P.HostId = P.LinkId = 0;
            P.ExtraSupports.Reset();
            P.Body.Reset();
            if (!P.Fixed() || !Module::ValidSpec(P.Spec) || !Module::SetCenter(P,Local.GetLocation()))
                return EPlacement::Invalid;
            P.FloorId = bOnWorld && FMath::Abs(Local.GetLocation().Z+Module::SolidBounds(P).Min.Z)<.01 ? P.Id : 0;
        }

        // 原位改造另有选区内的移动和回收规则。复制时只复用现场实体，不改它的身份、分组或损伤。
        TArray<const FPiece*> Matches;
        const FPiece* SharedBase = nullptr;
        if (!Refit && !Tail.IsEmpty())
        {
            Matches = Validation::MatchExisting(Parts,Expanded,Grid,Accepted);
            for (int32 I = 0; I < Matches.Num(); ++I)
            {
                const auto* Old = Matches[I];
                if (!Old) continue;
                if (!SharedBase && Expanded[I].GroundModule()) SharedBase = Old;
                ++Out.ReusedCount;
                Out.ReuseDigest = HashCombineFast(Out.ReuseDigest,HashCombineFast(GetTypeHash(I+1),GetTypeHash(Old->Id)));
            }
            if (Out.ReusedCount == Expanded.Num()) return EPlacement::NoChange;
        }

        // 先按原设计序号分配组路径，再移除复用项，为新增件连续编号并重建接点。
        if (Last > MAX_int32-(Expanded.Num()-Out.ReusedCount)) return EPlacement::Limit;
        if (!Refit) WritePaths(*Groups, Last+1, Expanded);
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
        Module::AutoLinkBatch(Parts,Expanded,Grid,Refit,Accepted);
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
    const FBlueprintDesign& Design,const FPiece& Anchor,FConstructionPlan& Out,const FBuildingGrid* Grid,
    const FPendingParts* Accepted)
{
    const auto Expanded = Blueprint::Expand(Parts,Design,Anchor,Out,nullptr,Grid,Accepted);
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
