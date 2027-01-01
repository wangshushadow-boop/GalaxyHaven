#include "Planet/GHPlanetInstance.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingState.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHTerrainSync.h"

bool UGHPlanetInstance::NeedsSave(bool bLeaving) const
{
    return Role() == EGHPlanetRole::Home && (bChanged || SavedTerrain != Revision() ||
        SavedBuildings != Structures().Revision() || (bMoved && (bLeaving || FPlatformTime::Seconds() >= NextMotionSave)));
}

void UGHPlanetInstance::MarkSaved()
{
    SavedTerrain = Revision();
    SavedBuildings = Structures().Revision();
    bChanged = bMoved = false;
    NextMotionSave = FPlatformTime::Seconds() + 15.;
}

// 天然格点由生成描述重建。只存最终改动，按原来的写入路径重建跨块索引与树木移除记录。
bool UGHPlanetInstance::SerializeChanges(FArchive& Ar)
{
    using namespace GH::Planet;
    if (!HomeTerrain || !GetOwner()->HasAuthority() || (Ar.IsLoading() && (Scene() || bOpenedBefore))) return false;
    auto& Field = *HomeTerrain;
    int32 Count = Field.Changes.Num();
    Ar << TerrainRevision << Count;
    if (Ar.IsError() || TerrainRevision < 0 || Count < 0) return false;
    // 每个格点按三个坐标、密度和回填材料编码。超预算时在遍历、建索引和打包建筑前终止。
    constexpr int64 SampleBytes = 3 * sizeof(int32) + sizeof(float) + sizeof(uint8);
    const int64 Limit = Ar.IsLoading() ? Ar.TotalSize() : Ar.GetMaxSerializeSize();
    if (Limit > 0 && Count * SampleBytes > Limit - Ar.Tell()) return false;
    if (Ar.IsSaving())
    {
        for (auto& [Key, Value] : Field.Changes)
        {
            auto Point = Key;
            uint8 Fill = Field.FillAt(Point);
            Ar << Point << Value << Fill;
        }
        if (const auto* OpenScene = Scene())
            for (const auto& Rock : OpenScene->GetRocks())
                if (Rock.IsValid()) Rock->SaveMotion();
    }
    else
    {
        for (int32 I = 0; I < Count; ++I)
        {
            FGHTerrainSample Sample;
            Ar << Sample.Point << Sample.Density << Sample.FillMaterial;
            if (Ar.IsError() || !Sample.Valid() || Field.Changes.Contains(Sample.Point)) return false;
            Field.SetSample(Sample.Point, Sample.Density);
            if (Sample.FillMaterial != GH::Inventory::ResourceCount)
                Field.Placed.Add(Sample.Point, GH::Inventory::EResource(Sample.FillMaterial));
        }
        for (const auto& Item : Field.EditedChunks) GroundChunks.FindOrAdd(Item.Key).Revision = TerrainRevision;
    }
    auto Cut = Field.RemovedTrees.Array();
    Ar << Cut << PendingRoots;
    if (Ar.IsError()) return false;
    if (Ar.IsLoading())
    {
        const auto Trees = Field.Trees();
        for (const int32 Slot : PendingRoots)
            if (!Trees.IsValidIndex(Slot)) return false;
        for (const int32 Id : Cut)
            if (Algo::BinarySearchBy(Trees, Id, &FTree::Id) == INDEX_NONE) return false;
        RecordTrees(Cut);
    }

    // 碎岩形状与当前运动独立于地表网格。保持数组顺序，避免开星时刚体和形状错配。
    int32 Rocks = Field.Fallen.Num();
    Ar << Rocks;
    if (Ar.IsError() || Rocks < 0) return false;
    for (int32 I = 0; I < Rocks; ++I)
    {
        FFallenRock Rock;
        FTransform Pose = FTransform::Identity;
        if (Ar.IsSaving())
        {
            Rock = Field.Fallen[I].Get();
            Pose = Rock.Pose.Get(FTransform(Frame().ToWorld(FVector(Rock.Origin))));
        }
        Ar << Rock.Cells << Pose << Rock.Velocity << Rock.AngularVelocity << Rock.bSleeping;
        constexpr int32 Side = FFallenRock::Side;
        if (Ar.IsError() || Rock.Cells.IsEmpty() || Rock.Cells.Num() > Side * Side * Side ||
            !Pose.IsValid() || Rock.Velocity.ContainsNaN() || Rock.AngularVelocity.ContainsNaN()) return false;
        if (Ar.IsLoading())
        {
            Rock.Pose = Pose;
            Rock.Origin = Rock.Cells[0];
            for (const auto Cell : Rock.Cells)
            {
                if (FVector(Cell).GetAbsMax() > 1.e6 + 32.) return false;
                Rock.Origin = Rock.Origin.ComponentMin(Cell);
            }
            for (const auto Cell : Rock.Cells)
                if ((Cell - Rock.Origin).GetMax() >= Side) return false;
            Field.Fallen.Add(MakeShared<FFallenRock>(MoveTemp(Rock)));
        }
    }
    return Structures().SerializeStructures(Ar);
}
