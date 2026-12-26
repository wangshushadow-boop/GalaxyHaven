#include "Building/GHAssemblyRefit.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"

namespace GH::Building::Blueprint
{
    namespace
    {
        struct FStockKey
        {
            FGHPartSpec Spec;
            bool operator==(const FStockKey&) const = default;
            friend uint32 GetTypeHash(const FStockKey& Key)
            {
                // 哈希只负责分桶，复用必须逐字段相同，包含切口与实际有效区间。
                const auto& S = Key.Spec;
                return uint32(S.Shape) | (uint32(S.Material)<<8) | (uint32(S.Finish)<<16);
            }
        };

        FIntVector PositionKey(const FPiece& P)
        {
            const auto V = P.Pose().GetLocation();
            return FIntVector(FMath::RoundToInt(V.X),FMath::RoundToInt(V.Y),FMath::RoundToInt(V.Z));
        }
    }

    bool MayReanchor(const FPiece& Old, const FPiece& Moved)
    {
        if (!Old.Fixed() || Old.Id != Moved.Id || Old.GroundModule() == Moved.GroundModule() ||
            Old.Spec != Moved.Spec || Old.Drill != Moved.Drill || Old.ModuleDamage != Moved.ModuleDamage ||
            !Old.BrokenSupports.IsEmpty() || !Old.BrokenFaces.IsEmpty() ||
            Old.Pose().Equals(Moved.Pose(),1.e-6)) return false;
        // 更换坐标基准不会改变接地资格。新的参考件及其坐标系由完整场景复核。
        return !Moved.GroundModule() || Moved.Floor.Equals(Old.Floor);
    }

    EPlacement PlanRefit(UWorld& World, const TArray<FPiece>& Parts, const FBlueprintDesign& Design,
        const TArray<int32>& Selected, int32 Base, int32 Revision, const TArray<int32>& Available, FConstructionPlan& Out)
    {
        if (Revision < 0 || Revision == MAX_int32 || Selected.Num() > Construction::MaxPieces)
            return EPlacement::Limit;
        FBlueprintDesign Before;
        TArray<FPiece> Source;
        auto Status = CaptureBlueprint(Parts,Selected,Base,Before,Source);
        if (Status != EPlacement::Ready) return Status;
        Status = ValidateBlueprint(Design);
        if (Status != EPlacement::Ready) return Status;

        const TSet<int32> Selection(Selected);
        auto Anchor = Source[0];
        Anchor.Id = 0;
        if (Selection.Contains(Anchor.FloorId)) Anchor.FloorId = 0;
        TMap<int32,int32> Original;
        TMultiMap<FIntVector,int32> At;
        auto Environment = Parts;
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& P = Parts[I];
            // 抬起整个选区后，外部实面也能提供坐标基准。只有选中项能复用或被撤下。
            if (P.GroundModule() || Selection.Contains(P.Id)) Original.Add(P.Id,I);
            if (!Selection.Contains(P.Id)) continue;
            At.Add(PositionKey(P),I);
            Environment[I].bRemoved = true;
        }
        FConstructionPlan Plan;
        Status = Expand(Environment,Design,Anchor,Plan,true);
        if (Status != EPlacement::Ready) return Status;
        Plan.Added.Reset();

        // 整组平移时，即便新位置恰好是相邻同规格件的旧位置，损伤和 ID 也应随原件移动。
        TMap<int32,int32> Remap;
        TSet<int32> Kept, Matched;
        for (int32 I = 0; I < Plan.Built.Num(); ++I)
        {
            const auto& P = Plan.Built[I];
            if (Source.Num() == Plan.Built.Num() && P.Spec == Source[I].Spec)
            {
                Remap.Add(P.Id,Source[I].Id);
                Matched.Add(Source[I].Id);
            }
        }
        for (const auto& P : Plan.Built)
        {
            if (Remap.Contains(P.Id)) continue;
            const auto Position = PositionKey(P);
            for (auto It = At.CreateConstKeyIterator(Position); It; ++It)
            {
                const auto& Old = Parts[It.Value()];
                if (Matched.Contains(Old.Id) || P.Spec != Old.Spec || !Old.Pose().Equals(P.Pose(),1.e-6)) continue;
                Matched.Add(Old.Id);
                Remap.Add(P.Id,Old.Id);
                break;
            }
        }

        // 数量变化时，每根剩余的旧方材最多复用一次。复制和改变切口都需要新的毛坯。
        TMap<FStockKey,TArray<int32>> Reusable;
        for (int32 I = Source.Num()-1; I >= 0; --I)
        {
            const auto& P = Source[I];
            if (!Matched.Contains(P.Id)) Reusable.FindOrAdd(FStockKey{P.Spec}).Add(P.Id);
        }
        int32 Last = Parts.Last().Id;
        for (const auto& P : Plan.Built)
        {
            if (Remap.Contains(P.Id)) continue;
            auto* Same = Reusable.Find(FStockKey{P.Spec});
            if (Same && !Same->IsEmpty())
            {
                const int32 Id = Same->Pop(EAllowShrinking::No);
                Matched.Add(Id);
                Remap.Add(P.Id,Id);
            }
            else
            {
                if (Last == MAX_int32) return EPlacement::Limit;
                Remap.Add(P.Id,++Last);
            }
        }

        TSet<int32> Retiring;
        TArray<int32> Vacated;
        for (const auto& P : Source)
        {
            if (Matched.Contains(P.Id)) continue;
            const auto Removal = CheckDismantle(World,P);
            if (Removal != EPlacement::Ready) return Removal;
            if (P.ModuleDamage || P.Drill.Edited() || !P.BrokenSupports.IsEmpty() ||
                !P.BrokenFaces.IsEmpty()) return EPlacement::Conflict;
            Retiring.Add(P.Id);
            Plan.Retired.Add(Original.FindChecked(P.Id));
            if (!Plan.Cost.Refund(P)) return EPlacement::Invalid;
        }
        Plan.Retired.Sort();
        Vacated = Plan.Retired;
        for (const auto& P : Parts)
            if (P.Fixed() && !Retiring.Contains(P.Id) && Retiring.Contains(P.FloorId))
                return EPlacement::Conflict;

        TSet<int32> Moving, Lifted;
        for (auto& P : Plan.Built)
        {
            P.Id = Remap.FindChecked(P.Id);
            for (auto* Id : {&P.HostId,&P.LinkId,&P.FloorId})
                if (const auto* Value = Remap.Find(*Id)) *Id = *Value;
            for (auto& Id : P.ExtraSupports)
                if (const auto* Value = Remap.Find(Id)) Id = *Value;
            const int32* Index = Original.Find(P.Id);
            const auto Target = P.Pose();
            if (!Index)
            {
                // 新成员可能挂到另一个旧地脚，用该地脚原有的坐标系表达同一世界姿态。
                const int32* Root = Original.Find(P.FloorId);
                if (Root && !P.Floor.Equals(Parts[*Root].Floor))
                {
                    P.Floor = Parts[*Root].Floor;
                    P.Twist = (P.Floor.GetRotation().Inverse()*Target.GetRotation()).GetNormalized();
                    if (!Module::SetCenter(P,P.Floor.InverseTransformPosition(Target.GetLocation())))
                        return EPlacement::Limit;
                }
                continue;
            }
            const auto& Old = Parts[*Index];
            if (Target.Equals(Old.Pose(),1.e-6))
            {
                P = Old;
                Kept.Add(P.Id);
                continue;
            }
            const auto CanMove = CheckDismantle(World,Old);
            if (CanMove != EPlacement::Ready) return CanMove;
            // 接地是位置的结果。移动复用原实例，只有离开地面时需要改用新支座的坐标系。
            if (!Old.BrokenSupports.IsEmpty() || !Old.BrokenFaces.IsEmpty()) return EPlacement::Conflict;
            Moving.Add(P.Id);
            Vacated.Add(*Index);
            const bool bAnchorChange = Old.GroundModule() != P.GroundModule();
            const int32 FloorId = bAnchorChange ? P.FloorId : Old.FloorId;
            P = Old;
            P.HostId = P.LinkId = 0;
            P.ExtraSupports.Reset();
            if (bAnchorChange)
            {
                P.FloorId = FloorId;
                P.Contacts = 0;
                if (Old.GroundModule())
                {
                    Lifted.Add(P.Id);
                    const int32* Root = Original.Find(FloorId);
                    P.Floor = Root ? Parts[*Root].Floor : Anchor.Floor;
                }
            }
            P.Twist = (Module::Orientation(Old.Rotation).Inverse()*P.Floor.GetRotation().Inverse()*
                Target.GetRotation()).GetNormalized();
            if (!Module::SetCenter(P,P.Floor.InverseTransformPosition(Target.GetLocation())))
                return EPlacement::Limit;
        }
        // 断口可能记在另一侧。旧根仍被引用时拒绝整笔，不能改坏选区外的坐标基准。
        if (!Moving.IsEmpty())
        {
            for (const auto& P : Parts)
            {
                if (P.Id != P.FloorId && Lifted.Contains(P.FloorId)) return EPlacement::Conflict;
                for (int32 Id : P.BrokenSupports)
                    if (Moving.Contains(Id)) return EPlacement::Conflict;
                for (const auto& Face : P.BrokenFaces)
                    if (Moving.Contains(Face.LowerId)) return EPlacement::Conflict;
                if (!P.Fixed() && P.GroundModule())
                    for (int32 K = 0; K < P.SupportCount(); ++K)
                        if (Lifted.Contains(P.SupportAt(K))) return EPlacement::Conflict;
            }
        }

        const auto Settings = Tuning(World);
        AssignGroups(Design,-(Revision+1),Plan.Built);
        for (auto& P : Plan.Built)
        {
            if (Kept.Contains(P.Id))
            {
                if (P.AssemblyPath != Parts[Original.FindChecked(P.Id)].AssemblyPath) Plan.Kept.Add(P);
                continue;
            }
            Status = Validation::CheckSpace(World,Parts,P,Settings,P.bSnappedRoot,0,Vacated);
            if (Status != EPlacement::Ready) return Status;
            if (Original.Contains(P.Id)) Plan.Updated.Add(P);
            else Plan.Added.Add(P);
        }
        if (!Plan.Added.IsEmpty() || !Plan.Updated.IsEmpty())
        {
            // 只在试算副本上将移动视作先离开旧位置、再占据新位置。提交时仍是同一 ID。
            FConstructionPlan Check;
            Check.Retired = MoveTemp(Vacated);
            Check.Added = Plan.Updated;
            Check.Added.Append(Plan.Added);
            Status = Construction::CheckStructure(Parts,Check,Settings,LoadRules(World));
            if (Status == EPlacement::Overload)
            {
                Out.Problem = Check.Problem;
                Out.Skipped = MoveTemp(Plan.Built);
                Out.RecordSkip(Status);
            }
            if (Status != EPlacement::Ready) return Status;
        }
        else if (!Plan.Retired.IsEmpty())
        {
            Status = Construction::CheckCut(Parts,Plan,LoadRules(World));
            if (Status != EPlacement::Ready) return Status;
        }
        if (!Plan.Added.IsEmpty())
        {
            // 现场增补的成员和复制用同一选料器，退还的原料不折抵本次成品消耗。
            auto Remaining = Available;
            if (!Stock::ReserveGroup(Remaining,Plan.Added,Plan.Cost)) return EPlacement::Shortage;
            int32 I = 0;
            for (auto& P : Plan.Built)
                if (Plan.Added.IsValidIndex(I) && P.Id == Plan.Added[I].Id) P.Spec = Plan.Added[I++].Spec;
        }
        Out = MoveTemp(Plan);
        return EPlacement::Ready;
    }
}
