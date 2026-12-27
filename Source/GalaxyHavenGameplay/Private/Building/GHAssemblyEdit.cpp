#include "Building/GHAssemblyEdit.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHStockSolid.h"

namespace GH::Building::Assembly
{
    namespace
    {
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
        return Rules::direct_group(ReadGroups(Design), PartId);
    }

    TArray<int32> Members(const FBlueprintDesign& Design, int32 GroupId)
    {
        if (!ValidGroupData(Design)) return {};
        const auto Ids = Rules::assembly_members(ReadGroups(Design), GroupId, Limits);
        TArray<int32> Result;
        if (!GroupId)
        {
            // 全选沿用设计中的实际编号。
            for (int32 Id : Ids) Result.Add(Design.Parts[Id-1].Id);
        }
        else if (!Ids.empty()) Result.Append(Ids.data(), int32(Ids.size()));
        return Result;
    }

    EPlacement Group(FBlueprintDesign& Design, TConstArrayView<int32> Ids, int32& GroupId)
    {
        if (Ids.IsEmpty() || Blueprint::ValidateLayout(Design) != EPlacement::Ready) return EPlacement::Invalid;
        const auto Plan = Rules::group_parts(ReadGroups(Design), {Ids.GetData(), size_t(Ids.Num())}, Limits);
        if (Plan.status == Rules::AssemblyStatus::Conflict) return EPlacement::Conflict;
        if (Plan.status == Rules::AssemblyStatus::Limit) return EPlacement::Limit;
        if (Plan.status != Rules::AssemblyStatus::Success) return EPlacement::Invalid;
        WriteGroups(Design, Plan);
        GroupId = Plan.group;
        return EPlacement::Ready;
    }

    EPlacement Ungroup(FBlueprintDesign& Design, int32 GroupId)
    {
        if (!ValidGroupData(Design)) return EPlacement::Invalid;
        const auto Plan = Rules::ungroup(ReadGroups(Design), GroupId, Limits);
        if (Plan.status != Rules::AssemblyStatus::Success) return EPlacement::Invalid;
        WriteGroups(Design, Plan);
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
        // 采集将基准件排到第一位，按实际采集顺序投影组成员。
        for (int32& Index : Indices) Index = Design.Parts[Index].Id;
        const auto Plan = Rules::project_assembly(ReadGroups(Design),
            {Indices.GetData(), size_t(Indices.Num())}, Root, Limits);
        if (Plan.status != Rules::AssemblyStatus::Success) return EPlacement::Invalid;
        WriteGroups(Draft, Plan);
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

        EPlacement Compose(FBlueprintDesign& Design, const FBlueprintDesign& Child, int32 Target,
            int32 HostId, int32& GroupId)
        {
            const auto Current = Blueprint::ValidateLayout(Design);
            if (Current != EPlacement::Ready) return Current;
            const auto Incoming = Blueprint::ValidateLayout(Child);
            if (Incoming != EPlacement::Ready) return Incoming;
            if (HostId < 0 || HostId > Design.Parts.Num() || Target < 0 || Target > Design.Groups.Num())
                return EPlacement::Invalid;
            const auto Plan = Rules::compose_assembly(ReadGroups(Design), ReadGroups(Child), Target, Limits);
            if (Plan.hierarchy.status == Rules::AssemblyStatus::PartLimit) return EPlacement::Limit;
            if (Plan.hierarchy.status != Rules::AssemblyStatus::Success) return EPlacement::Invalid;
            const auto* Previous = Plan.replaced_first ? &Design.Parts[Plan.replaced_first-1] : nullptr;
            const auto Move = Placement(Design, Child, HostId, Previous);
            FBlueprintDesign Draft;
            WriteGroups(Draft, Plan.hierarchy);
            Draft.Parts.Reserve(int32(Plan.sources.size()));
            TMap<int32,int32> Ids;
            Ids.Reserve(int32(Plan.sources.size()));
            // 子设计与原图使用不同的临时编号，原图指向被替换件的支点不会误连到新件。
            const int32 Offset = Design.Parts.Num();
            for (int32 Source : Plan.sources)
            {
                Ids.Add(Source, Draft.Parts.Num()+1);
                if (Source <= Offset)
                {
                    Draft.Parts.Add(Design.Parts[Source-1]);
                    continue;
                }
                auto& P = Draft.Parts.Add_GetRef(Child.Parts[Source-Offset-1]);
                P.Floor = P.Floor * Move;
                P.Id = Source;
                if (P.FloorId) P.FloorId += Offset;
                if (P.HostId) P.HostId += Offset;
                if (P.LinkId) P.LinkId += Offset;
                for (auto& Id : P.ExtraSupports) Id += Offset;
            }
            for (auto& P : Draft.Parts) Blueprint::RemapPart(P,Ids);
            const auto Done = Commit(Draft,Design);
            if (Done == EPlacement::Ready) GroupId = Plan.hierarchy.group;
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
