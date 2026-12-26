#include "Building/GHBlueprintInternal.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"

namespace GH::Building::Blueprint
{
    // 镜像时反转局部 Y 轴，保持正交坐标系。
    FQuat Mirrored(FQuat Q)
    {
        return FQuat(-Q.X,Q.Y,-Q.Z,Q.W);
    }

    void Orient(FPiece& P,const FTransform& Base,int32 Quarters,bool bMirror)
    {
        const auto Pose = P.Pose();
        auto Center = Pose.GetLocation();
        auto Facing = Pose.GetRotation();
        if (bMirror)
        {
            Center.Y *= -1.;
            Facing = Mirrored(Facing);
        }
        const auto Spin = Module::Orientation(uint8((Quarters & 3)*6));
        P.Floor = Base;
        P.Rotation = 0;
        P.Twist = (Spin*Facing).GetNormalized();
        Module::SetCenter(P,Spin.RotateVector(Center));
    }

    EPlacement Expand(const TArray<FPiece>& Parts,const FBlueprintDesign& Design,
        const FPiece& Anchor,FConstructionPlan& Out,bool bRefit,const FBuildingGrid* Grid)
    {
        Out = {};
        if (!Design.CanPlace() || !Anchor.Floor.IsValid() || !ValidGroups(Design)) return EPlacement::Invalid;
        const int32 Last = Parts.Num() ? Parts.Last().Id : 0;
        if (Design.Parts.Num()>Construction::MaxPieces) return EPlacement::Limit;
        // 以落点所在的基准平面组织坐标。每件与地形的接触在展开后单独计算。
        const bool bOnWorld = !Anchor.Id;
        int32 BaseId = Anchor.FloorId;
        Out.Built.Reserve(Design.Parts.Num());
        for (const auto& Item : Design.Parts)
        {
            auto& P = Out.Built.Add_GetRef(Item);
            const auto Local = Item.Pose();
            P.Id = Out.Built.Num();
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
        if (!bRefit && !Parts.IsEmpty())
        {
            Matches = Validation::MatchExisting(Parts,Out.Built,Grid);
            for (int32 I = 0; I < Matches.Num(); ++I)
            {
                const auto* Old = Matches[I];
                if (!Old) continue;
                if (!SharedBase && Out.Built[I].GroundModule()) SharedBase = Old;
                ++Out.ReusedCount;
                Out.ReuseDigest = HashCombineFast(Out.ReuseDigest,HashCombineFast(GetTypeHash(I+1),GetTypeHash(Old->Id)));
            }
            if (Out.ReusedCount == Out.Built.Num()) return EPlacement::NoChange;
        }

        // 先按原设计序号分配组路径，再移除复用项，为新增件连续编号并重建接点。
        if (Last > MAX_int32-(Out.Built.Num()-Out.ReusedCount)) return EPlacement::Limit;
        AssignGroups(Design,Last+1,Out.Built);
        if (Out.ReusedCount)
            Out.Built.RemoveAll([&](const FPiece& P) { return Matches[P.Id-1] != nullptr; });
        for (int32 I = 0; I < Out.Built.Num(); ++I)
        {
            auto& P = Out.Built[I];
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
            for (auto& P : Out.Built)
            {
                const auto Pose = P.Pose();
                P.Floor = SharedBase->Floor;
                P.Twist = (P.Floor.GetRotation().Inverse()*Pose.GetRotation()).GetNormalized();
                if (!Module::SetCenter(P,P.Floor.InverseTransformPosition(Pose.GetLocation())))
                    return EPlacement::Limit;
            }
        }
        Module::AutoLinkBatch(Parts,Out.Built,Grid);
        if (!BaseId && bRefit)
        {
            // 整个选区抬离地面时，按实际实面取选区外的支座。接点按编号排序，旧件总在新件前。
            const auto* Member = Out.Built.FindByPredicate([Last](const FPiece& P)
                { return P.HostId > 0 && P.HostId <= Last; });
            if (Member)
            {
                const auto* Support = Parts.FindByPredicate([Member](const FPiece& P)
                    { return P.Id == Member->HostId && P.Fixed(); });
                if (Support) BaseId = Support->FloorId;
            }
        }
        if (!BaseId) return EPlacement::NeedSupport;
        for (auto& P : Out.Built)
            if (!P.FloorId) P.FloorId = BaseId;
        Out.Added = Out.Built;
        return EPlacement::Ready;
    }
}

GH::Building::EPlacement GH::Building::PlanBlueprint(const UWorld& World,const TArray<FPiece>& Parts,
    const FBlueprintDesign& Design,const FPiece& Anchor,FConstructionPlan& Out,const FBuildingGrid* Grid)
{
    const auto Expanded = Blueprint::Expand(Parts,Design,Anchor,Out,false,Grid);
    if (Expanded!=EPlacement::Ready) return Expanded;
    const auto Settings = Tuning(World);
    FText* Hint = World.GetNetMode()==NM_Client ? &Out.OccupiedHint : nullptr;
    for (auto& P : Out.Added)
    {
        const auto Space = Validation::CheckSpace(World,Parts,P,Settings,P.bSnappedRoot,0,{},Hint);
        if (Space!=EPlacement::Ready)
        {
            Out.Problem = P.Id;
            return Space;
        }
        if (!Out.Cost.AddPiece(P)) return EPlacement::Invalid;
    }
    return Construction::CheckStructure(Parts,Out,Settings,LoadRules(World));
}
