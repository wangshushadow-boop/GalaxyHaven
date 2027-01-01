#include "Players/GHPlayerSlot.h"
#include "Engine/World.h"
#include "Debug/GHBusinessValidation.h"
#include "Debug/GHDebug.h"

void FGHPlanetHold::Exchange(FGHOfflinePlayer& Data)
{
    Inventory.Exchange(Data.Inventory);
    Jobs.Exchange(Data.Session.Camp, Data.Session.Production, Data.Session.Journal.Production);
    Swap(Receipts, Data.Session.Rewards.Receipts);
}

void FGHPlayerSlot::RebuildAway(FGHProductionState& Local) const
{
    Local.ClearAway();
    for (const auto& Pair : Holds)
        for (const auto& Place : Pair.Value.Jobs.Production.Places) Local.AddAway(Place);
}

FString FGHPlayerSlot::CheckArrival(const UWorld& World, const FString& Planet, const FGHInventorySnapshot& Bag,
    const FGHJournal& Journal) const
{
    if (!Bag.Revision) return TEXT("背包尚未就绪");
    auto Next = Bag;
    if (Current != Planet)
    {
        if (const auto* Local = Holds.Find(Planet)) Next.Chest = Local->Inventory.Chest;
        else Next.Chest.Init(0, GH::Inventory::MaterialCount());
    }
    return GH::Debug::ValidateLimits(Next, Journal, int32(GH::Debug::Read(&World, EGHParam::WoodLimit)),
        int32(GH::Debug::Read(&World, EGHParam::MaterialLimit)));
}

void FGHPlayerSlot::Arrive(const FString& Planet, FGHOfflinePlayer& Data)
{
    if (Current == Planet) return;
    auto& Journal = Data.Session.Journal;
    if (!Current.IsEmpty())
    {
        Journal.Production.ClearAway();
        Holds.Add(Current).Exchange(Data);
        FGHPlanetHold Local;
        if (Holds.RemoveAndCopyValue(Planet, Local)) Local.Exchange(Data);
        else Data.Inventory.Snapshot.Chest.Init(0, GH::Inventory::MaterialCount());
        // 异地设备与时钟不复制过来，保留其未来交付和失厂所需的版本及格位。
        RebuildAway(Journal.Production);
        Journal.FacilityChanged = Journal.Revision;
    }
    Current = Planet;
}
