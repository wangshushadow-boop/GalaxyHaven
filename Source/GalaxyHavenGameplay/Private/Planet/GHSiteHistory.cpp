#include "Planet/GHPlanetInstance.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingState.h"
#include "Planet/GHHomeScene.h"

void UGHPlanetInstance::FSiteHistory::Record(int32 Revision, const FBox& Bounds)
{
    if (Changes.IsEmpty()) Changes.Init(FBox(ForceInit), Capacity);
    Changes[Revision % Capacity] = Bounds;
}

bool UGHPlanetInstance::FSiteHistory::Unchanged(int32 From, int32 Current, const FBox& Area) const
{
    if (From < 0 || From > Current) return false;
    if (From == Current) return true;
    if (!Area.IsValid || Area.ContainsNaN() || Current - From > Capacity || Changes.IsEmpty()) return false;
    while (From < Current)
    {
        const auto& Changed = Changes[(++From) % Capacity];
        if (!Changed.IsValid || Changed.ContainsNaN() || Changed.Intersect(Area)) return false;
    }
    return true;
}

bool UGHPlanetInstance::IsCurrentSite(int32 Terrain, int32 Building, const FBox& Area) const
{
    const auto* Buildings = EditableStructures();
    return Buildings && GroundHistory.Unchanged(Terrain, TerrainRevision, Area) &&
        StructureHistory.Unchanged(Building, Buildings->Revision(), Area);
}

void UGHPlanetInstance::RecordGroundChange(TConstArrayView<FIntVector> Dirty, TConstArrayView<int32> TreeIds)
{
    using namespace GH::Planet;
    FBox Bounds(ForceInit);
    for (const auto Key : Dirty) Bounds += Frame().ToWorld(FHomeTerrain::ChunkBoundsM(Key));
    for (const int32 Id : TreeIds)
    {
        const auto Trees = HomeTerrain->Trees();
        const int32 I = Algo::BinarySearchBy(Trees, Id, &FTree::Id);
        if (I == INDEX_NONE) return GroundHistory.Record(TerrainRevision, FBox(ForceInit));
        const auto& Tree = Trees[I];
        const FVector Root = Frame().ToWorld(Tree.RootM);
        Bounds += FBox::BuildAABB(Root, FVector((Tree.HeightM + Tree.RadiusM) * 100. + 30.));
    }
    GroundHistory.Record(TerrainRevision, Bounds);
}
