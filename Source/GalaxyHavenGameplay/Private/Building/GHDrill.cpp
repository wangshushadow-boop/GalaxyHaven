#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHStockSolid.h"
#include "Building/GHVoxelDrill.h"
#include "GameToolsSpace.h"
#include <span>

bool FGHDrillShape::Valid() const
{
    if (!FMath::IsFinite(Remaining) || Remaining < 0 || Remaining > 1 || Boxes.Num() > MaxBoxes) return false;
    if (Remaining == 1 || Remaining == 0) return Boxes.IsEmpty();
    for (const auto& Box : Boxes)
        if (!Box.IsValid || Box.ContainsNaN() || Box.GetExtent().GetMin() <= 0)
            return false;
    return !Boxes.IsEmpty();
}

namespace GH::Building::Geometry
{
    static bool CutBoxes(const FPartGeometry& Part, const Aabb& Cutter, FPartGeometry& Candidate)
    {
        TArray<Aabb,TInlineAllocator<8>> Pieces;
        bool bCut = false;
        for (int32 I = 0; I < Part.BoxCount(); ++I)
        {
            const auto Source = ToAabb(CollisionBounds(Part.LocalBox(I)));
            const auto Difference = gametools::math::subtract_aabb(Source,Cutter,UE_SMALL_NUMBER,.1);
            if (!Difference) return false;
            bCut |= Difference->cut;
            Pieces.Append(Difference->pieces.data(),int32(Difference->count));
        }
        if (!bCut) return false;
        std::span<Aabb> Remaining(Pieces.GetData(),size_t(Pieces.Num()));
        if (Pieces.Num() <= FGHDrillShape::MaxBoxes * 2)
            Remaining = gametools::math::merge_full_faces(Remaining);
        Candidate.Drill.Boxes.Reserve(int32(Remaining.size()));
        for (const auto& Box : Remaining) Candidate.Drill.Boxes.Add(ToBox(Box));
        if (!Module::Solid::RestrictDrill(Candidate) ||
            Candidate.VolumeCm3() >= Part.VolumeCm3()-UE_DOUBLE_SMALL_NUMBER) return false;
        return true;
    }
}

bool GH::Building::FPiece::CutLocal(FVector Point, double Radius)
{
    if (Kind != EPart::Module || Point.ContainsNaN() || !FMath::IsFinite(Radius) || Radius <= 0) return false;
    // 刀盒内接选区球。首刀给小型完整构件留出余量。
    double Half = Radius / FMath::Sqrt(3.);
    if (!Drill.Edited()) Half = FMath::Min(Half,Extent().GetMax() * .8);
    // 边界向选区内取整，连续移动钻头时避免产生大量狭长碎片。
    constexpr double Step = Geometry::DrillStepCm;
    Aabb Cutter;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        Cutter.min[Axis] = Step * FMath::CeilToDouble((Point[Axis]-Half) / Step);
        Cutter.max[Axis] = Step * FMath::FloorToDouble((Point[Axis]+Half) / Step);
    }
    FPartGeometry Candidate{Kind,Spec,{}};
#if WITH_DEV_AUTOMATION_TESTS
    const bool bCompare = VoxelDrill::Enabled();
    const double Start = bCompare ? FPlatformTime::Seconds() : 0.;
#endif
    const bool bAccepted = Geometry::CutBoxes(*this,Cutter,Candidate);
#if WITH_DEV_AUTOMATION_TESTS
    if (bCompare)
        VoxelDrill::Compare(*this,Cutter,Candidate,bAccepted,1000.*(FPlatformTime::Seconds()-Start));
#endif
    if (!bAccepted) return false;
    Drill = MoveTemp(Candidate.Drill);
    // 余料可能已经失去与地形接触的部分，交由现场重新采样。
    Contacts = 0;
    return true;
}
