#include "Building/GHAssemblyEdit.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHStockSolid.h"

namespace GH::Building::Assembly
{
    namespace
    {
        // 按旧编号投影到新设计，清除空分支，并保持其余兄弟的顺序。
        void ProjectGroups(TArray<FAssemblyGroup>& Groups, const TMap<int32,int32>& Ids, int32 Root = 0)
        {
            // 逆序标记有成员的分支，正序用新组号替换标记。提取时选中组本身成为隐式根。
            TArray<int32> Index;
            Index.SetNumZeroed(Groups.Num()+1);
            for (int32 I = Groups.Num()-1; I >= Root; --I)
            {
                auto& G = Groups[I];
                for (int32& Id : G.Members) Id = Ids.FindRef(Id);
                G.Members.Remove(0);
                if (Index[I+1] || !G.Members.IsEmpty()) Index[I+1] = Index[G.Parent] = 1;
            }
            Index[Root] = 0;
            int32 Kept = 0;
            for (int32 I = Root; I < Groups.Num(); ++I)
            {
                if (!Index[I+1]) continue;
                auto& G = Groups[I];
                G.Parent = Index[G.Parent];
                if (Kept != I) Groups[Kept] = MoveTemp(G);
                Index[I+1] = ++Kept;
            }
            Groups.SetNum(Kept);
        }

        // 偶数格方材的几何中心在两格之间。选靠近中间的一格作为组合编辑的旋转和拼接基准。
        FTransform CellPose(const FPiece& Part)
        {
            Module::Solid::FGrid Points;
            Module::Solid::Anchors(Part.Spec,1,Points);
            auto Pose = Part.Pose();
            Pose.AddToTranslation(Pose.GetUnitAxis(EAxis::Z)*Points[(Points.Num()-1)/2].Z);
            return Pose;
        }

        EPlacement Commit(FBlueprintDesign& Draft, FBlueprintDesign& Out)
        {
            const auto Check = ValidateBlueprint(Draft);
            if (Check != EPlacement::Ready) return Check;
            Out = MoveTemp(Draft);
            return EPlacement::Ready;
        }

    }

    int32 Owner(const FBlueprintDesign& Design, int32 PartId)
    {
        for (int32 I = 0; I < Design.Groups.Num(); ++I)
            if (Design.Groups[I].Members.Contains(PartId)) return I+1;
        return 0;
    }

    TArray<int32> Members(const FBlueprintDesign& Design, int32 GroupId)
    {
        TArray<int32> Result;
        if (GroupId < 0 || GroupId > Design.Groups.Num() || !Blueprint::ValidGroups(Design)) return Result;
        if (!GroupId)
        {
            for (const auto& P : Design.Parts) Result.Add(P.Id);
            return Result;
        }
        TBitArray<> InGroup(false,Design.Groups.Num()+1);
        for (int32 Id = GroupId; Id <= Design.Groups.Num(); ++Id)
        {
            const auto& G = Design.Groups[Id-1];
            if (Id != GroupId && !InGroup[G.Parent]) continue;
            InGroup[Id] = true;
            Result.Append(G.Members);
        }
        Result.Sort();
        return Result;
    }

    EPlacement Group(FBlueprintDesign& Design, TConstArrayView<int32> Ids, int32& GroupId)
    {
        if (Ids.IsEmpty() || Blueprint::ValidateLayout(Design) != EPlacement::Ready) return EPlacement::Invalid;
        // 父编号总小于子编号。逆序累加各组总件数和命中数，一次遍历定位最低公共父组。
        TBitArray<> Chosen(false,Design.Parts.Num()+1);
        for (int32 Id : Ids)
        {
            if (Id <= 0 || Id > Design.Parts.Num() || Chosen[Id]) return EPlacement::Invalid;
            Chosen[Id] = true;
        }
        struct FCount { int32 Total = 0, Selected = 0; };
        TArray<FCount> Counts;
        Counts.SetNum(Design.Groups.Num()+1);
        TArray<int32> Owners;
        Owners.SetNumZeroed(Design.Parts.Num()+1);
        int32 Parent = 0;
        for (int32 I = Design.Groups.Num(); I > 0; --I)
        {
            const auto& G = Design.Groups[I-1];
            auto& Count = Counts[I];
            Count.Total += G.Members.Num();
            for (int32 Id : G.Members)
            {
                Owners[Id] = I;
                if (Chosen[Id]) ++Count.Selected;
            }
            if (!Parent && Count.Selected == Ids.Num()) Parent = I;
            Counts[G.Parent].Total += Count.Total;
            Counts[G.Parent].Selected += Count.Selected;
        }
        // 跨兄弟选择必须包含完整子树，禁止暗中拆散子组。
        TSet<int32> Adopt;
        for (int32 I = Parent+1; I <= Design.Groups.Num(); ++I)
        {
            if (Design.Groups[I-1].Parent != Parent || !Counts[I].Selected) continue;
            if (Counts[I].Selected != Counts[I].Total) return EPlacement::Conflict;
            Adopt.Add(I);
        }
        FAssemblyGroup Wrapper;
        Wrapper.Parent = Parent;
        for (int32 Id : Ids)
            if (Owners[Id] == Parent) Wrapper.Members.Add(Id);

        // 只复制将要变动的分组表。大设计里的所有几何和连接数据均保持原位。
        auto Groups = Design.Groups;
        if (Parent) Groups[Parent-1].Members.RemoveAll([&](int32 Id){ return Chosen[Id]; });
        const int32 Insert = Adopt.IsEmpty() ? Groups.Num() : Parent;
        for (int32 I = Insert; I < Groups.Num(); ++I)
        {
            int32& Above = Groups[I].Parent;
            if (Adopt.Contains(I+1)) Above = Insert+1;
            else if (Above > Insert) ++Above;
        }
        Groups.Insert(MoveTemp(Wrapper),Insert);
        Swap(Design.Groups,Groups);
        if (!Blueprint::ValidGroups(Design))
        {
            Swap(Design.Groups,Groups);
            return EPlacement::Limit;
        }
        GroupId = Insert+1;
        return EPlacement::Ready;
    }

    EPlacement Ungroup(FBlueprintDesign& Design, int32 GroupId)
    {
        if (GroupId <= 0 || GroupId > Design.Groups.Num() || !Blueprint::ValidGroups(Design))
            return EPlacement::Invalid;
        auto& Groups = Design.Groups;
        const auto& Removed = Groups[GroupId-1];
        if (Removed.Parent) Groups[Removed.Parent-1].Members.Append(Removed.Members);
        for (auto& G : Groups)
        {
            if (G.Parent == GroupId) G.Parent = Removed.Parent;
            else if (G.Parent > GroupId) --G.Parent;
        }
        Groups.RemoveAt(GroupId-1);
        return EPlacement::Ready;
    }

    EPlacement Transform(FBlueprintDesign& Design, int32 GroupId, FIntVector DeltaCm, int32 Quarters)
    {
        const auto Ids = Members(Design,GroupId);
        if (!GroupId || Ids.IsEmpty() || Blueprint::ValidateLayout(Design) != EPlacement::Ready)
            return EPlacement::Invalid;
        const int32 Turns = (Quarters % 4 + 4) % 4;
        if (!Turns && DeltaCm == FIntVector::ZeroValue) return EPlacement::NoChange;
        auto Draft = Design;
        const FVector Pivot = CellPose(Draft.Parts[Ids[0]-1]).GetLocation();
        const FQuat Rotation(FVector::UpVector,UE_DOUBLE_HALF_PI*Turns);
        const FTransform Delta(Rotation,Pivot-Rotation.RotateVector(Pivot)+FVector(DeltaCm));
        for (const int32 Id : Ids)
        {
            auto& P = Draft.Parts[Id-1];
            P.Floor = P.Floor * Delta;
        }
        return Commit(Draft,Design);
    }

    static EPlacement SelectParts(const FBlueprintDesign& Design, TConstArrayView<int32> Ids,
        int32 BaseId, int32 Root, FBlueprintDesign& Out)
    {
        const auto Status = Blueprint::ValidateLayout(Design);
        if (Status != EPlacement::Ready) return Status;
        if (Ids.IsEmpty() || !Ids.Contains(BaseId)) return EPlacement::NeedFloor;
        if (Ids.Num() > Design.Parts.Num()) return EPlacement::Invalid;
        FBlueprintDesign Draft;
        TArray<int32> Indices;
        const auto Captured = CaptureBlueprint(Design.Parts,Ids,BaseId,Draft,&Indices);
        if (Captured != EPlacement::Ready) return Captured;
        TMap<int32,int32> Map;
        for (int32 I = 0; I < Indices.Num(); ++I) Map.Add(Design.Parts[Indices[I]].Id,I+1);
        Draft.Groups = Design.Groups;
        ProjectGroups(Draft.Groups,Map,Root);
        return Commit(Draft,Out);
    }

    EPlacement Subset(const FBlueprintDesign& Design, TConstArrayView<int32> Ids, int32 BaseId, FBlueprintDesign& Out)
    {
        return SelectParts(Design,Ids,BaseId,0,Out);
    }

    EPlacement Extract(const FBlueprintDesign& Design, int32 GroupId, FBlueprintDesign& Out)
    {
        const auto Selection = Members(Design,GroupId);
        if (!GroupId || Selection.IsEmpty()) return EPlacement::Invalid;
        return SelectParts(Design,Selection,Selection[0],GroupId,Out);
    }

    EPlacement Remove(FBlueprintDesign& Design, int32 GroupId)
    {
        const TSet<int32> Removed(Members(Design,GroupId));
        if (!GroupId || Removed.IsEmpty()) return EPlacement::Invalid;
        TArray<int32> Keep;
        for (const auto& P : Design.Parts)
            if (!Removed.Contains(P.Id)) Keep.Add(P.Id);
        if (Keep.IsEmpty()) return EPlacement::Invalid;
        return Subset(Design,Keep,Keep[0],Design);
    }

    namespace
    {
        FBox Bounds(TConstArrayView<FPiece> Parts)
        {
            FBox Box(ForceInit);
            for (const auto& P : Parts) Box += P.WorldBounds();
            return Box;
        }

        // 替换时对齐被替换组的基准件。指定宿主时放到其上方，否则在右侧留出编辑位置。
        FTransform Placement(const FBlueprintDesign& Design, const FBlueprintDesign& Child, int32 HostId,
            const FPiece* Previous)
        {
            const auto First = CellPose(Child.Parts[0]);
            if (Previous) return First.Inverse() * CellPose(*Previous);
            const auto Incoming = Bounds(Child.Parts);
            const auto& Host = Design.Parts[HostId ? HostId-1 : 0];
            auto Offset = CellPose(Host).GetLocation()-First.GetLocation();
            if (HostId)
                Offset.Z = Host.WorldBounds().Max.Z-Incoming.Min.Z;
            else
            {
                Offset.X = Bounds(Design.Parts).Max.X-Incoming.Min.X;
                // 未选宿主时只消除侧向的半格偏差，保留子组原来的相对位置。
                Offset.Y -= FMath::GridSnap(Offset.Y,double(Module::PitchCm));
                Offset.Z -= FMath::GridSnap(Offset.Z,double(Module::PitchCm));
            }
            return FTransform(Offset);
        }

        void Nest(FBlueprintDesign& Draft, int32 Target, const FBlueprintDesign& Child)
        {
            const int32 Offset = Draft.Parts.Num();
            TArray<int32> Parents{Target};
            TBitArray<> Assigned(false,Child.Parts.Num()+1);
            for (auto Group : Child.Groups)
            {
                Group.Parent = Parents[Group.Parent];
                for (int32& Id : Group.Members)
                {
                    Assigned[Id] = true;
                    Id += Offset;
                }
                Parents.Add(Draft.Groups.Add(MoveTemp(Group))+1);
            }
            for (const auto& P : Child.Parts)
                if (!Assigned[P.Id]) Draft.Groups[Target-1].Members.Add(Offset + P.Id);
        }

        EPlacement Compose(FBlueprintDesign& Design, const FBlueprintDesign& Child, int32 Target,
            int32 HostId, int32& GroupId)
        {
            const auto Current = Blueprint::ValidateLayout(Design);
            if (Current != EPlacement::Ready) return Current;
            const auto Incoming = Blueprint::ValidateLayout(Child);
            if (Incoming != EPlacement::Ready) return Incoming;
            if (HostId < 0 || HostId > Design.Parts.Num() || Target < 0 || Target > Design.Groups.Num())
                return EPlacement::Invalid;
            const auto Old = Target ? Members(Design,Target) : TArray<int32>{};
            if (Design.Parts.Num()-Old.Num()+Child.Parts.Num() > MaxDesignParts) return EPlacement::Limit;
            const auto* Previous = Old.IsEmpty() ? nullptr : &Design.Parts[Old[0]-1];
            const auto Move = Placement(Design,Child,HostId,Previous);
            auto Draft = Design;
            if (!Target) Target = Draft.Groups.AddDefaulted()+1;
            Nest(Draft,Target,Child);
            const int32 Offset = Draft.Parts.Num();
            const TSet<int32> Removed(Old);
            Draft.Parts.RemoveAll([&](const auto& P){return Removed.Contains(P.Id);});
            const int32 At = Old.IsEmpty() ? Draft.Parts.Num() : Old[0]-1;
            Draft.Parts.Insert(Child.Parts,At);
            for (int32 I = At; I < At+Child.Parts.Num(); ++I)
            {
                auto& P = Draft.Parts[I];
                P.Floor = P.Floor * Move;
                P.Id += Offset;
                if (P.FloorId) P.FloorId += Offset;
                if (P.HostId) P.HostId += Offset;
                if (P.LinkId) P.LinkId += Offset;
                for (auto& Id : P.ExtraSupports) Id += Offset;
            }

            // 先投影组与成员，再重编号。被替换掉的支点不沿用历史引用，落位时按真实接触复核。
            TMap<int32,int32> Ids;
            for (int32 I = 0; I < Draft.Parts.Num(); ++I) Ids.Add(Draft.Parts[I].Id,I+1);
            ProjectGroups(Draft.Groups,Ids);
            for (auto& P : Draft.Parts) Blueprint::RemapPart(P,Ids);
            const auto Done = Commit(Draft,Design);
            if (Done == EPlacement::Ready) GroupId = Target;
            return Done;
        }
    }

    EPlacement Append(FBlueprintDesign& Design, const FBlueprintDesign& Child, int32& GroupId, int32 HostId)
    {
        return Compose(Design,Child,0,HostId,GroupId);
    }

    EPlacement Replace(FBlueprintDesign& Design, int32 GroupId, const FBlueprintDesign& Child)
    {
        if (!GroupId) return EPlacement::Invalid;
        return Compose(Design,Child,GroupId,0,GroupId);
    }
}
