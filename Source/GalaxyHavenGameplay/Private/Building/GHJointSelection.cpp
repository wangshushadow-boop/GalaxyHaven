#include "Building/GHBuildPreview.h"
#include "Building/GHPartShape.h"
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
    static const Module::FContactPatch* LivePatch(const FPiece& Lower, const FPiece& Upper,
        const Module::FContactPatches& Group, bool bIncludeBroken = false)
    {
        const Module::FContactPatch* Best = nullptr;
        double Area = 0.;
        for (const auto& Face : Group)
        {
            if (Face.Area <= Area || (!bIncludeBroken && Module::IsBroken(Lower,Upper,Face))) continue;
            Best = &Face;
            Area = Face.Area;
        }
        return Best;
    }

    void JointMarkers(const FPiece& Lower, const FPiece& Upper, TArray<FVector>& Markers)
    {
        Markers.Reset();
        Module::FContactGroups Groups;
        Module::ContactGroups(Lower,Upper,Groups);
        for (const auto& Group : Groups)
            if (const auto* Patch = LivePatch(Lower,Upper,Group))
                Markers.Add(Upper.Floor.TransformPosition(Patch->Center));
    }

    int32 JointCount(TConstArrayView<FPiece> Parts, const FPiece& Upper)
    {
        int32 Count = 0;
        Module::FContactGroups Groups;
        for (int32 I = 0; I < Upper.SupportCount(); ++I)
        {
            const auto* Lower = FindLower(Parts,Upper.SupportAt(I));
            if (Lower) Module::ContactGroups(*Lower,Upper,Groups);
            // 失去实体的老接头仍占一个位置，避免玩家点到别的支撑件。
            Count += Lower ? FMath::Max(Groups.Num(),1) : 1;
        }
        return Count;
    }

    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker, TArray<FGHBrokenFace>* Cut)
    {
        LowerId = 0;
        if (Cut) Cut->Reset();
        if (Index < 0 || !Upper.Fixed()) return EPlacement::Invalid;
        if (Upper.GroundModule() && !Upper.SupportCount()) return EPlacement::NeedPost;
        Module::FContactGroups Groups;
        for (int32 I = 0; I < Upper.SupportCount(); ++I)
        {
            const auto* Support = FindLower(Parts,Upper.SupportAt(I));
            if (Support) Module::ContactGroups(*Support,Upper,Groups);
            const int32 Count = Support ? FMath::Max(Groups.Num(),1) : 1;
            if (Index >= Count)
            {
                Index -= Count;
                continue;
            }
            if (!Support || !Support->Fixed() || (Upper.GroundModule() && !Support->GroundModule()) ||
                !Groups.IsValidIndex(Index)) return EPlacement::Stale;
            LowerId = Support->Id;
            const auto& Group = Groups[Index];
            const auto* Patch = LivePatch(*Support,Upper,Group);
            if (!Patch || !Support->Supports(Upper))
            {
                if (Marker)
                    if (const auto* Old = LivePatch(*Support,Upper,Group,true))
                        *Marker = Upper.Floor.TransformPosition(Old->Center);
                return EPlacement::BrokenJoint;
            }
            if (Marker) *Marker = Upper.Floor.TransformPosition(Patch->Center);
            if (Groups.Num() > 1)
            {
                int32 Entries = Upper.BrokenFaces.Num();
                for (const auto& Face : Group)
                {
                    if (Module::IsBroken(*Support,Upper,Face)) continue;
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
            }
            return EPlacement::Ready;
        }
        return EPlacement::Invalid;
    }
}
