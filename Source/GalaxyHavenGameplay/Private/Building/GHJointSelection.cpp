#include "Building/GHBuildPreview.h"
#include "Building/GHModulePlacement.h"

namespace GH::Building
{
    static const FPiece* FindLower(TConstArrayView<FPiece> Parts, int32 Id)
    {
        if (Id <= 0) return nullptr;
        if (Parts.IsValidIndex(Id-1) && Parts[Id-1].Id == Id) return &Parts[Id-1];
        return Parts.FindByPredicate([&](const FPiece& P){ return P.Id == Id; });
    }

    // 标记取面积最大的完好接面中心。直接取整组包围盒中心会把标记画进空隙。
    static const Module::FContactPatch* LargestPatch(const Module::FContactPatches& Group, bool bIncludeBroken = false)
    {
        const Module::FContactPatch* Best = nullptr;
        for (const auto& Face : Group)
            if ((bIncludeBroken || !Face.bBroken) && Face.Area > (Best ? Best->Area : 0.)) Best = &Face;
        return Best;
    }

    void JointMarkers(const FPiece& Lower, const FPiece& Upper, TArray<FVector>& Markers)
    {
        Markers.Reset();
        Module::FContactGroups Groups;
        Module::ContactGroups(Lower,Upper,Groups);
        for (const auto& Group : Groups)
            if (const auto* Patch = LargestPatch(Group))
                Markers.Add(Upper.Floor.TransformPosition(Patch->Center));
    }

    struct FJointPick
    {
        const FPiece* Lower = nullptr;
        Module::FContactPatches Faces;
        bool bMultiple = false;
    };

    static int32 ScanJoints(TConstArrayView<FPiece> Parts, const FPiece& Upper,
        FJointPick* Pick = nullptr, int32 Index = 0, bool bCountAll = true)
    {
        int32 Count = 0;
        Module::FContactGroups Groups;
        for (int32 I = 0; I < Upper.SupportCount(); ++I)
        {
            const auto* Lower = FindLower(Parts,Upper.SupportAt(I));
            if (Lower) Module::ContactGroups(*Lower,Upper,Groups);
            else Groups.Reset();
            // 失去实体的老接头仍占一个位置，避免玩家点到别的支撑件。
            const int32 Slot = Index-Count;
            Count += FMath::Max(Groups.Num(),1);
            const bool bSelected = Slot >= 0 && Index < Count;
            // 客户端轮换越界时回到第一项。先保留首组，避免回头再求交。
            if (!Pick || (!bSelected && (!bCountAll || I != 0))) continue;
            Pick->Lower = Groups.IsEmpty() ? nullptr : Lower;
            Pick->bMultiple = Groups.Num() > 1;
            if (Pick->Lower) Pick->Faces = MoveTemp(Groups[bSelected ? Slot : 0]);
            if (!bCountAll) break;
        }
        return Count;
    }

    int32 JointCount(TConstArrayView<FPiece> Parts, const FPiece& Upper)
    {
        return ScanJoints(Parts,Upper);
    }

    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut, int32* Total)
    {
        LowerId = 0;
        if (Cut) Cut->Reset();
        if (Total) *Total = 0;
        if (Index < 0 || !Upper.Fixed()) return EPlacement::Invalid;
        if (Upper.GroundModule() && !Upper.SupportCount()) return EPlacement::NeedPost;
        FJointPick Pick;
        const int32 Count = ScanJoints(Parts,Upper,&Pick,Index,Total != nullptr);
        if (Total) *Total = Count;
        if (!Count || (!Total && Index >= Count)) return EPlacement::Invalid;
        const auto* Support = Pick.Lower;
        if (!Support || !Support->Fixed() || (Upper.GroundModule() && !Support->GroundModule()))
            return EPlacement::Stale;
        LowerId = Support->Id;
        // 候选来自 Upper 的支撑表。该组存在完好面时，无需重新计算整对方材的接面。
        const auto* Patch = Support->Id != Upper.Id ? LargestPatch(Pick.Faces) : nullptr;
        if (!Patch)
        {
            if (Marker)
                if (const auto* Old = LargestPatch(Pick.Faces,true))
                    *Marker = Upper.Floor.TransformPosition(Old->Center);
            return EPlacement::BrokenJoint;
        }
        if (Marker) *Marker = Upper.Floor.TransformPosition(Patch->Center);
        if (!Pick.bMultiple) return EPlacement::Ready;
        int32 Entries = Upper.BrokenFaces.Num();
        for (const auto& Face : Pick.Faces)
        {
            if (Face.bBroken) continue;
            if (++Entries > FGHBrokenFace::MaxFaces)
            {
                if (Cut) Cut->Reset();
                return EPlacement::Limit;
            }
            if (!Cut) continue;
            auto& Broken = Cut->AddDefaulted_GetRef();
            Broken.LowerId = LowerId;
            Broken.Direction = Face.Direction;
            Broken.Min = Face.Bounds.Min;
            Broken.Max = Face.Bounds.Max;
        }
        return EPlacement::Ready;
    }
}
