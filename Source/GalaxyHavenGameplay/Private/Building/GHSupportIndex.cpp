#include "Building/GHSupportIndex.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHModulePlacement.h"

namespace GH::Building
{
    void FSupportIndex::Add(const FPiece& Part, int32 Index)
    {
        check(Parts.Num() == Index);
        Parts.Add(&Part);
        ById.Add(Part.Id,Index);
        if (Part.Kind == EPart::Foundation || IsDeck(Part.Kind))
            Surfaces.Add(Part.FloorId,Index);
        if (Part.Kind == EPart::Beam || Part.Kind == EPart::Post || Part.Kind == EPart::Wall)
            Layers.Add(FIntPoint(Part.FloorId,Part.Level),Index);
        if (Part.Kind == EPart::Module && (Part.Spec.Shape == EGHShape::Rod1 ||
            Part.Spec.Shape == EGHShape::Rod2 || Part.Spec.Shape == EGHShape::Rod4))
        {
            const int64 Base = int64(Part.LocalCm.Z)+FMath::RoundToInt64(Part.Extent().Z)-int64(Geometry::PostHeight);
            if (!(Base % int64(StoreyCm)))
                Layers.Add(FIntPoint(Part.FloorId,int32(Base/int64(StoreyCm))),Index);
        }
    }

    int32 FSupportIndex::Find(int32 Id) const
    {
        const auto* Index = ById.Find(Id);
        return Index ? *Index : INDEX_NONE;
    }

    FSupportIndex::FIndices FSupportIndex::Gather(const FPiece& Upper) const
    {
        FIndices Candidates;
        if (IsRoot(Upper.Kind)) return Candidates;
        const auto ByReference = [&](int32 Id)
        {
            if (Id > 0)
                if (const auto* Index = ById.Find(Id)) Candidates.Add(*Index);
        };
        if (Upper.Kind == EPart::Module)
        {
            for (int32 I = 0; I < Upper.SupportCount(); ++I) ByReference(Upper.SupportAt(I));
        }
        else if (Upper.Kind == EPart::Block)
            Surfaces.MultiFind(Upper.FloorId,Candidates);
        else if (Upper.Kind == EPart::Beam || IsDeck(Upper.Kind) || Upper.Kind == EPart::Roof)
        {
            Layers.MultiFind(FIntPoint(Upper.FloorId,Upper.Level),Candidates);
            ByReference(Upper.LinkId);
        }
        else ByReference(Upper.HostId ? Upper.HostId : Upper.FloorId);

        // 重复声明同一接面不会带来额外承重。新件的声明数与实际匹配数会在批量校验中比对。
        Candidates.Sort();
        TSet<int32> Broken;
        if (Upper.Kind == EPart::Module && Upper.BrokenSupports.Num() > 8)
            for (int32 Id : Upper.BrokenSupports) Broken.Add(Id);
        int32 Num = 0;
        for (const int32 Index : Candidates)
        {
            if (Num && Candidates[Num-1] == Index) continue;
            const auto& Lower = *Parts[Index];
            if (Upper.Kind == EPart::Module)
            {
                if (Lower.Id == Upper.Id || (Broken.IsEmpty() ? Upper.BrokenSupports.Contains(Lower.Id) :
                    Broken.Contains(Lower.Id))) continue;
                FVector Contact;
                int32 Direction;
                if (!Module::ContactFace(Lower,Upper,Contact,Direction)) continue;
            }
            else if (!Lower.Supports(Upper)) continue;
            Candidates[Num++] = Index;
        }
        Candidates.SetNum(Num,EAllowShrinking::No);
        return Candidates;
    }
}
