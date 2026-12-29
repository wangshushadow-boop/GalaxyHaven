#include "Building/GHAssemblyRefit.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHPartShape.h"
#include "Building/GHStockSelection.h"
#include "Engine/World.h"

namespace GH::Building::Blueprint
{
    namespace
    {
        struct FStockKey
        {
            const FPartGeometry* Part;
            bool operator==(const FStockKey& Other) const
            {
                return Part->Spec == Other.Part->Spec && Part->DesignShape() == Other.Part->DesignShape();
            }
            friend uint32 GetTypeHash(const FStockKey& Key)
            {
                // 哈希只负责分桶，复用必须逐字段相同，包含切口与实际有效区间。
                const auto& S = Key.Part->Spec;
                const uint32 Stock = uint32(S.Shape) | (uint32(S.Material)<<8) | (uint32(S.Finish)<<16);
                const auto Cut = [](double Cm) { return Cm == 0. ? 0u : ::GetTypeHash(Cm); };
                const auto Span = HashCombineFast(Cut(S.StartCm),Cut(S.EndCm));
                return HashCombineFast(Stock,HashCombineFast(Span,Key.Part->DesignShape().NumBoxes()));
            }
        };

        FIntVector PositionKey(const FPiece& P)
        {
            const auto V = P.Pose().GetLocation();
            return FIntVector(FMath::RoundToInt(V.X),FMath::RoundToInt(V.Y),FMath::RoundToInt(V.Z));
        }
    }

    bool MayReanchor(const FPieceState& Old, const FPieceState& Moved)
    {
        if (Old.bRemoved || Old.GroupId || Old.Id != Moved.Id || Old.GroundModule() == Moved.GroundModule() ||
            !Old.SameGeometry(Moved) || Old.ModuleDamage != Moved.ModuleDamage ||
            !Old.BrokenSupports.IsEmpty() || !Old.BrokenFaces.IsEmpty() ||
            Old.Pose().Equals(Moved.Pose(),1.e-6)) return false;
        // 更换坐标基准不会改变接地资格。新的参考件及其坐标系由完整场景复核。
        return !Moved.GroundModule() || Moved.Floor.Equals(Old.Floor);
    }

    EPlacement PlanRefit(UWorld& World, const TArray<FPiece>& Parts, const FPlacement& Placement,
        const TArray<int32>& Selected, int32 Base, int32 Revision, const TArray<int32>& Available, FConstructionPlan& Out)
    {
        if (Revision < 0 || Revision == MAX_int32 || Selected.Num() > Construction::MaxPieces)
            return EPlacement::Limit;
        const auto Rules = LoadRules(World);
        FBuildingGrid Local;
        const auto* Grid = Load::GridFor(Parts,Rules);
        if (!Grid)
        {
            Local.Reset(Parts);
            Grid = &Local;
        }
        TArray<int32> Source;
        {
            FBlueprintDesign Before;
            const auto Capture = CaptureBlueprint(Parts,Selected,Base,Before,&Source,Grid);
            if (Capture != EPlacement::Ready) return Capture;
        }
        if (!Placement.Layout)
        {
            const auto Check = ValidateBlueprint(Placement.Design);
            if (Check != EPlacement::Ready) return Check;
        }

        // 抬起选区时只排除选中编号，外部实面仍可作为支座，无需复制现场。
        TMap<int32,int32> Original;
        for (int32 Index : Source) Original.Add(Parts[Index].Id,Index);
        const auto& First = Parts[Source[0]];
        FPiece Anchor;
        Anchor.Floor = First.Floor;
        if (!Original.Contains(First.FloorId)) Anchor.FloorId = First.FloorId;
        FConstructionPlan Plan;
        auto Status = Expand(Parts,Placement,Anchor,Plan,&Original,Grid);
        if (Status != EPlacement::Ready) return Status;
        auto& Draft = Plan.BlueprintDraft;

        const auto RootOf = [&](int32 Id) -> const FPiece*
        {
            const int32 I = Grid->FindSlot(Id);
            return I != INDEX_NONE && (Original.Contains(Id) || Parts[I].GroundModule()) ? &Parts[I] : nullptr;
        };

        // 展开时已校验并连续分配临时编号，按设计下标记录最终编号即可。
        const int32 FirstId = Draft[0].Id;
        TArray<int32> Remap;
        Remap.SetNumZeroed(Draft.Num());
        TSet<int32> Matched;
        // 整组平移时，即便新位置恰好是相邻同规格件的旧位置，损伤和 ID 也应随原件移动。
        if (Source.Num() == Draft.Num())
        {
            for (int32 I = 0; I < Draft.Num(); ++I)
            {
                const auto& Old = Parts[Source[I]];
                if (FStockKey{&Draft[I]} != FStockKey{&Old}) continue;
                Remap[I] = Old.Id;
                Matched.Add(Old.Id);
            }
        }
        if (Matched.Num() != Draft.Num())
        {
            TMultiMap<FIntVector,int32> At;
            auto Ordered = Source;
            Ordered.Sort();
            for (int32 I : Ordered)
                if (!Matched.Contains(Parts[I].Id)) At.Add(PositionKey(Parts[I]),I);
            for (const auto& P : Draft)
            {
                auto& Id = Remap[P.Id-FirstId];
                if (Id) continue;
                const auto Position = PositionKey(P);
                for (auto It = At.CreateConstKeyIterator(Position); It; ++It)
                {
                    const auto& Old = Parts[It.Value()];
                    if (Matched.Contains(Old.Id) || FStockKey{&P} != FStockKey{&Old} || !Old.Pose().Equals(P.Pose(),1.e-6)) continue;
                    Matched.Add(Old.Id);
                    Id = Old.Id;
                    break;
                }
            }
        }

        // 仍有缺件时才按规格寻找可移动的旧件。每根旧件最多复用一次。
        if (Matched.Num() < Draft.Num())
        {
            TMap<FStockKey,TArray<int32>> Reusable;
            for (int32 I = Source.Num()-1; I >= 0; --I)
            {
                const auto& P = Parts[Source[I]];
                if (!Matched.Contains(P.Id)) Reusable.FindOrAdd(FStockKey{&P}).Add(P.Id);
            }
            int32 Last = Parts.Last().Id;
            for (const auto& P : Draft)
            {
                auto& Id = Remap[P.Id-FirstId];
                if (Id) continue;
                auto* Same = Reusable.Find(FStockKey{&P});
                if (Same && !Same->IsEmpty())
                {
                    Id = Same->Pop(EAllowShrinking::No);
                    Matched.Add(Id);
                }
                else Id = ++Last;
            }
        }

        TSet<int32> Retiring;
        for (int32 Index : Source)
        {
            const auto& P = Parts[Index];
            if (Matched.Contains(P.Id)) continue;
            const auto Removal = CheckDismantle(World,P);
            if (Removal != EPlacement::Ready) return Removal;
            if (!P.Intact()) return EPlacement::Conflict;
            Retiring.Add(P.Id);
            Plan.Retired.Add(Index);
            if (!Plan.Cost.Refund(P)) return EPlacement::Invalid;
        }
        Plan.Retired.Sort();
        auto Vacated = Plan.Retired;
        for (int32 Id : Retiring)
            if (!Grid->AllOnFloor(Id,[&](int32 I) { return !Parts[I].Fixed() || Retiring.Contains(Parts[I].Id); }))
                return EPlacement::Conflict;

        TSet<int32> Moving, Lifted;
        const auto Resolve = [&](int32& Id)
        {
            if (Id >= FirstId && Remap.IsValidIndex(Id-FirstId)) Id = Remap[Id-FirstId];
        };
        for (auto& P : Draft)
        {
            for (auto* Id : {&P.Id,&P.HostId,&P.LinkId,&P.FloorId}) Resolve(*Id);
            for (auto& Id : P.ExtraSupports) Resolve(Id);
            const int32* Index = Original.Find(P.Id);
            if (!Index)
            {
                // 新成员可能挂到另一个旧地脚，用该地脚原有的坐标系表达同一世界姿态。
                const auto* Root = RootOf(P.FloorId);
                if (Root && !P.Floor.Equals(Root->Floor) && !RebaseDraft(P,Root->Floor))
                    return EPlacement::Limit;
                continue;
            }
            const auto& Old = Parts[*Index];
            const auto Target = P.Pose();
            if (Target.Equals(Old.Pose(),1.e-6))
            {
                P = Old;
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
                    const auto* Root = RootOf(FloorId);
                    P.Floor = Root ? Root->Floor : Anchor.Floor;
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
            for (int32 Id : Lifted)
                if (!Grid->AllOnFloor(Id,[&](int32 I){ return Parts[I].Id == Id; })) return EPlacement::Conflict;
            TSet<int32> Uppers;
            for (int32 Id : Moving) Grid->CollectUppers(Id,Uppers);
            for (int32 I : Uppers)
            {
                const auto& P = Parts[I];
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
        if (Placement.Layout) WritePaths(*Placement.Layout->Groups,-(Revision+1),Draft);
        else if (!AssignGroups(Placement.Design,-(Revision+1),Draft)) return EPlacement::Invalid;
        for (auto& P : Draft)
        {
            const int32* Index = Original.Find(P.Id);
            if (Index && !Moving.Contains(P.Id))
            {
                if (P.AssemblyPath != Parts[*Index].AssemblyPath) Plan.Kept.Add(P);
                continue;
            }
            Status = Validation::CheckSpace(World,Parts,P,Settings,Vacated);
            if (Status != EPlacement::Ready) return Status;
            if (Index) Plan.Updated.Add(P);
            else Plan.Added.Add(P);
        }
        if (!Plan.Added.IsEmpty() || !Plan.Updated.IsEmpty())
        {
            // 只在试算副本上将移动视作先离开旧位置、再占据新位置。提交时仍是同一 ID。
            FConstructionPlan Check;
            Check.Retired = MoveTemp(Vacated);
            const int32 Moved = Plan.Updated.Num();
            Check.Added = MoveTemp(Plan.Updated);
            Check.Added.Append(MoveTemp(Plan.Added));
            Status = Construction::CheckStructure(Parts,Check,Rules);
            if (Status == EPlacement::Overload)
            {
                Out.Problem = Check.Problem;
                Out.Skipped = MoveTemp(Draft);
                Out.RecordSkip(Status);
            }
            if (Status != EPlacement::Ready) return Status;
            if (!Moved) Plan.Added = MoveTemp(Check.Added);
            else
            {
                Plan.Added.Reserve(Check.Added.Num()-Moved);
                for (int32 I = Moved; I < Check.Added.Num(); ++I) Plan.Added.Add(MoveTemp(Check.Added[I]));
                Check.Added.SetNum(Moved,EAllowShrinking::No);
                Plan.Updated = MoveTemp(Check.Added);
            }
        }
        else if (!Plan.Retired.IsEmpty())
        {
            Status = Construction::CheckCut(Parts,Plan,Rules);
            if (Status != EPlacement::Ready) return Status;
        }
        if (!Plan.Added.IsEmpty())
        {
            // 现场增补的成员和复制用同一选料器，退还的原料不折抵本次成品消耗。
            Stock::FGroupQuote Quote;
            if (!Quote.Plan(Available,Plan.Added,Plan.Cost)) return EPlacement::Shortage;
            Quote.Apply(Plan.Added);
            int32 I = 0;
            for (auto& P : Draft)
                if (Plan.Added.IsValidIndex(I) && P.Id == Plan.Added[I].Id) P.Spec = Plan.Added[I++].Spec;
        }
        Out = MoveTemp(Plan);
        return EPlacement::Ready;
    }
}
