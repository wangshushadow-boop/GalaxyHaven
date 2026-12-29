#include "Planet/GHTerrainSync.h"
#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHPlanetInstance.h"
#include "Planet/GHHomeTerrain.h"

namespace
{
    constexpr int32 TerrainPageSize = 1024;
}

bool GH::Planet::FCoverage::SameActors(const FCoverage& Other) const
{
    return Groups.Num() == Other.Groups.Num() && Groups.Includes(Other.Groups) && Rocks == Other.Rocks;
}

bool GH::Planet::FCoverage::RocksReady(const UWorld& World) const
{
    if (Rocks.IsEmpty()) return true;
    // 按冻结时的形状清单核对。上一批尚未离开的刚体以及提前到达的下一批不阻塞本批。
    TArray<uint32> Installed;
    for (const auto* Rock : TActorRange<AGHFallenRock>(&World))
    {
        const auto* Body = Rock->GetRootComponent();
        if (Rock->GetRock() && Body && Body->IsCollisionEnabled() && Body->IsPhysicsStateCreated() &&
            Algo::BinarySearch(Rocks, Rock->ShapeCRC()) != INDEX_NONE) Installed.Add(Rock->ShapeCRC());
    }
    Installed.Sort();
    return Installed == Rocks;
}

void FGHTerrainPage::Collect(const UGHPlanetInstance& Home, const GH::Planet::FCoverage& Previous,
    const GH::Planet::FCoverage& Target)
{
    Revision = Home.Revision();
    Generation = Target.Generation;
    if (Base == INDEX_NONE) Added = Target.Keys.Array();
    else if (Generation != Previous.Generation)
    {
        Added = Target.Keys.Difference(Previous.Keys).Array();
        Released = Previous.Keys.Difference(Target.Keys).Array();
    }
    bActors = Base == INDEX_NONE || !Previous.SameActors(Target);
    if (bActors)
    {
        Groups = Target.Groups.Array();
        Rocks = Target.Rocks;
    }

    TSet<FIntVector> Points;
    if (Base != Revision || Generation != Previous.Generation)
        Home.CollectTerrain(Target.Keys, Previous.Keys, Base, Replaced, Points, RemovedTrees);
    const auto Field = Home.Terrain();
    Samples.Reserve(Points.Num());
    for (const auto Point : Points)
    {
        auto& Sample = Samples.AddDefaulted_GetRef();
        Sample.Point = Point;
        Sample.Density = Field->GetChanges().FindChecked(Point);
        Sample.FillMaterial = Field->FillAt(Point);
    }
    Total = Num();
}

int32 FGHTerrainPage::Num() const
{
    return Added.Num() + Released.Num() + Replaced.Num() + Groups.Num() +
        Rocks.Num() + Samples.Num() + RemovedTrees.Num();
}

FGHTerrainPage FGHTerrainPage::Slice(int32 Start) const
{
    FGHTerrainPage Page;
    Page.Base = Base;
    Page.Revision = Revision;
    Page.Building = Building;
    Page.Generation = Generation;
    Page.bActors = bActors;
    Page.Offset = Start;
    Page.Total = Total;
    int32 Budget = TerrainPageSize;
    const auto Take = [&](const auto& Source, auto& Dest)
    {
        const int32 Skip = FMath::Min(Start, Source.Num());
        Start -= Skip;
        const int32 Count = FMath::Min(Budget, Source.Num() - Skip);
        if (Count) Dest.Append(Source.GetData() + Skip, Count);
        Budget -= Count;
    };
    Take(Added, Page.Added);
    Take(Released, Page.Released);
    Take(Replaced, Page.Replaced);
    Take(Groups, Page.Groups);
    Take(Rocks, Page.Rocks);
    Take(Samples, Page.Samples);
    Take(RemovedTrees, Page.RemovedTrees);
    return Page;
}

bool GH::Planet::FTerrainInbox::Append(const FGHTerrainPage& Page, int32 Current)
{
    if (Page.Offset != Received || Page.Total < Received || Page.Building < 0 ||
        Page.Revision < 0 || Page.Revision < Current || (Page.Base != INDEX_NONE && Page.Base != Current) ||
        Page.Num() != FMath::Min(TerrainPageSize, Page.Total - Received) ||
        (!Page.bActors && (!Page.Groups.IsEmpty() || !Page.Rocks.IsEmpty())) ||
        RemovedTrees.Num() + Page.RemovedTrees.Num() > MaxHomeTrees) return false;

    if (Revision == INDEX_NONE)
    {
        Base = Page.Base;
        Revision = Page.Revision;
        Building = Page.Building;
        Total = Page.Total;
        Target.Generation = Page.Generation;
        bActors = Page.bActors;
    }
    if (Page.Base != Base || Page.Revision != Revision || Page.Building != Building ||
        Page.Total != Total || Page.Generation != Target.Generation || Page.bActors != bActors) return false;

    for (const auto& Sample : Page.Samples)
    {
        const auto Material = Sample.FillMaterial;
        if (!FMath::IsFinite(Sample.Density) || FVector(Sample.Point).GetAbsMax() > 1.e6 + 32. ||
            Values.Contains(Sample.Point)) return false;
        if (Material != Inventory::ResourceCount)
        {
            if (Sample.Density >= 0 || (Material != Inventory::Soil && Material != Inventory::Stone)) return false;
            Fills.Add(Sample.Point, static_cast<Inventory::EResource>(Material));
        }
        Values.Add(Sample.Point, Sample.Density);
    }
    for (int32 Group : Page.Groups)
    {
        if (Group <= 0 || Target.Groups.Contains(Group)) return false;
        Target.Groups.Add(Group);
    }
    Target.Rocks.Append(Page.Rocks);
    Added.Append(Page.Added);
    Released.Append(Page.Released);
    Replaced.Append(Page.Replaced);
    RemovedTrees.Append(Page.RemovedTrees);
    Received += Page.Num();
    return true;
}

bool GH::Planet::FTerrainInbox::Prepare(const UGHPlanetInstance& Home, const FCoverage& Previous)
{
    if (Received != Total || !Target.Generation || Target.Generation < Previous.Generation ||
        !Algo::IsSorted(Target.Rocks)) return false;
    if (Base == INDEX_NONE)
    {
        if (!Released.IsEmpty() || !bActors) return false;
    }
    else
    {
        const bool bChanged = !Added.IsEmpty() || !Released.IsEmpty();
        if (Target.Generation != Previous.Generation + uint32(bChanged)) return false;
        Target.Keys = Previous.Keys;
    }
    for (const auto Key : Added)
    {
        if (Target.Keys.Contains(Key) || !FChunkSamples::ForKey(Key)) return false;
        Target.Keys.Add(Key);
    }
    for (const auto Key : Released)
        if (!Previous.Keys.Contains(Key) || !Target.Keys.Remove(Key)) return false;
    if (!bActors)
    {
        Target.Groups = Previous.Groups;
        Target.Rocks = Previous.Rocks;
    }
    if (Target.Keys.IsEmpty()) return false;
    Prepared = Home.PrepareTerrain(Target.Keys, Previous.Keys, Replaced,
        Values, Fills, RemovedTrees, Base, Revision);
    return Prepared.IsValid();
}
