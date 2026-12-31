#include "Home/GHHomeFixtures.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"

void GH::Home::FixtureChanged(UWorld& World)
{
    if (const auto* Game = World.GetGameState<AGHGalaxyGameState>())
        Game->Planet().MarkChanged();
}

bool AGHFieldStation::SerializeMill(FArchive& Archive)
{
    Archive << WorkplaceId << FacilityId << FloorId << MillMount << MillMembers << bMillInUse;
    return !Archive.IsError() && WorkplaceId > 0 && FacilityId > 0 && FloorId > 0 &&
        MillMount.IsValid() && MillMembers.Contains(FloorId);
}

bool GH::Home::SerializeFixtures(UWorld& World, FArchive& Archive)
{
    TArray<AGHFieldStation*> Mills;
    TArray<FTransform> Chests;
    if (Archive.IsSaving())
    {
        for (auto* Chest : TActorRange<AGHStorageChest>(&World)) Chests.Add(Chest->GetActorTransform());
        for (auto* Mill : TActorRange<AGHFieldStation>(&World))
            if (Mill->FloorId) Mills.Add(Mill);
    }
    int32 Count = Mills.Num();
    Archive << Chests << Count;
    if (Archive.IsError() || Chests.Num() > 1 || Count < 0 ||
        (Archive.IsLoading() && Count > (Archive.TotalSize() - Archive.Tell()) / int64(sizeof(int32)))) return false;
    for (const auto& Pose : Chests)
    {
        if (!Pose.IsValid()) return false;
        if (Archive.IsLoading() && !IsValid(World.SpawnActor<AGHStorageChest>(Pose.GetLocation(), Pose.Rotator()))) return false;
    }
    TSet<int32> Seen;
    for (int32 I = 0; I < Count; ++I)
    {
        auto* Mill = Archive.IsSaving() ? Mills[I] :
            World.SpawnActorDeferred<AGHFieldStation>(AGHFieldStation::StaticClass(), FTransform::Identity);
        if (!IsValid(Mill) || !Mill->SerializeMill(Archive) || Seen.Contains(Mill->WorkplaceId))
        {
            if (Archive.IsLoading() && IsValid(Mill)) Mill->Destroy();
            return false;
        }
        Seen.Add(Mill->WorkplaceId);
        if (Archive.IsLoading())
        {
            Mill->FinishSpawning(Mill->MountPose());
            if (!IsValid(Mill)) return false;
        }
    }
    return true;
}

bool FGHPlayerSlot::RestoreHome(UWorld& World, const FString& Planet)
{
    if (GH::Planet::Role(World) != EGHPlanetRole::Home) return true;
    if (!Offline || !Online.IsValid()) return false;
    if (!GH::Home::Allowed(*Online.Get(), EGHHomeRight::Manage)) return true;

    // 进星时才解析实体，便于先从主星登录或由访客先开星。工单与运营计时由 Work.Restore 接手。
    auto* Hold = Current == Planet ? nullptr : &Holds.FindOrAdd(Planet);
    auto& Storage = Hold ? Hold->Inventory.Storage : Offline->Inventory.Storage;
    auto& Chest = Hold ? Hold->Inventory.Chest : Offline->Inventory.Snapshot.Chest;
    auto& Paused = Hold ? Hold->Jobs.Work : Offline->Session.Production;
    const auto& Production = Hold ? Hold->Jobs.Production : Offline->Session.Journal.Production;
    if (Chest.IsEmpty()) Chest.Init(0, GH::Inventory::MaterialCount());
    Storage.Reset();
    for (auto* Box : TActorRange<AGHStorageChest>(&World))
    {
        if (Storage.IsValid()) return false;
        Storage = Box;
    }
    if (!Storage.IsValid() && (!Production.Farm.Empty() ||
        Chest.ContainsByPredicate([](int32 Count){ return Count > 0; }))) return false;

    // 支撑丢失的工位不另建实体，恢复时按失厂规则结算。
    for (auto& Pair : Paused) Pair.Value.Station.Reset();
    for (auto* Mill : TActorRange<AGHFieldStation>(&World))
    {
        if (!Mill->FloorId) continue;
        const auto* Place = Production.Find(Mill->WorkplaceId);
        if (!Place || Place->bLost)
        {
            // 工单结算先于支撑轮询时，已失厂的实体可能还在等待销毁。
            if (Mill->HasSupport()) return false;
            continue;
        }
        auto& Station = Paused.FindOrAdd(Mill->WorkplaceId).Station;
        if (Station.IsValid()) return false;
        Station = Mill;
    }
    return true;
}
