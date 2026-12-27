#include "Inventory/GHStock.h"
#include "Inventory/GHInventoryComponent.h"
#include <gametools/inventory/batch.hpp>
#include <algorithm>

int32 FGHInventorySnapshot::StockCount(uint8 Material, EGHShape Shape) const
{
    const int32 Slot = GH::Stock::Index(Material,Shape);
    return Stock.IsValidIndex(Slot) ? Stock[Slot] : 0;
}

int32 FGHInventorySnapshot::MaxStockCraft(uint8 Material, EGHShape Shape, GH::Inventory::FAmounts* OutUnits) const
{
    GH::Inventory::FAmounts Units{};
    const bool bValid = GH::Stock::GetIngredients(Material,Shape,Units);
    // 缺料、满仓或背包还没同步时，营地面板仍需显示每根方材的用料。
    if (OutUnits) *OutUnits = Units;
    if (!bValid || Bag.Num() != GH::Inventory::ResourceCount || Stock.Num() != GH::Stock::SlotCount) return 0;
    const int32 Current = StockCount(Material,Shape);
    if (Current < 0 || Current >= GH::Stock::Capacity) return 0;
    int32 Count = GH::Stock::Capacity - Current;
    for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I)
        if (Units[I]) Count = FMath::Min(Count,Bag[I] / Units[I]);
    return FMath::Max(0,Count);
}

GH::Inventory::EChange FGHInventorySnapshot::PlanStockCraft(uint8 Material, EGHShape Shape, int32 Count)
{
    using namespace GH::Inventory;
    const int32 Slot = GH::Stock::Index(Material,Shape);
    if (Slot == INDEX_NONE || Count <= 0 || Count > GH::Stock::Capacity ||
        Stock.Num() != GH::Stock::SlotCount || Bag.Num() != ResourceCount ||
        Stock[Slot] < 0 || Stock[Slot] > GH::Stock::Capacity) return EChange::Invalid;
    FAmounts Deltas{};
    if (Count > MaxStockCraft(Material,Shape,&Deltas))
        return Count > GH::Stock::Capacity - Stock[Slot] ? EChange::NoCapacity : EChange::Insufficient;
    // 每批只产一根入专用仓。上限已逐项按库存取整，乘积不会超过该项库存。
    for (int32& Amount : Deltas) Amount *= -Count;
    const auto Result = PlanMaterials(Deltas);
    if (Result == EChange::Success) Stock[Slot] += Count;
    return Result;
}

GH::Inventory::EChange FGHStockPayment::Prepare(const FGHInventorySnapshot& Source, const GH::Stock::FDelta& Cost)
{
    using namespace GH::Inventory;
    using namespace gametools::inventory;
    PreparedFor = nullptr;
    if (Source.Revision <= 0 || Source.Layout.Version <= 0) return EChange::Stale;
    if (Source.Revision >= LastRegularVersion) return EChange::Exhausted;
    if (!Cost.HasCharge() || Source.Stock.Num() != GH::Stock::SlotCount ||
        Source.Fractions.Num() != ResourceCount) return EChange::Invalid;
    for (const int32 Change : Cost.Changes)
        if (Change > 0) return EChange::Invalid;
    static constexpr auto Limits = []
    {
        GH::Stock::FCounts All{};
        All.fill(GH::Stock::Capacity);
        return All;
    }();
    std::copy_n(Source.Stock.GetData(), Stock.size(), Stock.begin());
    const auto Paid = apply_batch(Stock, Cost.Changes, Limits);
    if (Paid == BatchStatus::InsufficientSource) return EChange::Insufficient;
    if (Paid != BatchStatus::Success) return EChange::Invalid;

    FAmounts Gains{};
    constexpr int64 Scale = GH::Stock::UnitsPerItem;
    for (int32 I = 0; I < ResourceCount; ++I)
    {
        const int64 Amount = Cost.Returns[I];
        const int32 Previous = Source.Fractions[I];
        if (Amount < 0 || Amount > int64(MAX_int32)*Scale || Previous < 0 || Previous >= Scale) return EChange::Invalid;
        Gains[I] = int32((Amount + Previous) / Scale);
        Fractions[I] = int32((Amount + Previous) % Scale);
    }
    Layout = {};
    if (Gains != FAmounts{})
    {
        const auto Result = Source.PrepareMaterials(Gains, EGrant::Materials, Bag, Layout);
        if (Result != EChange::Success) return Result;
    }
    PreparedFor = &Source;
    Revision = Source.Revision;
    LayoutVersion = Source.Layout.Version;
    return EChange::Success;
}

bool FGHStockPayment::Apply(FGHInventorySnapshot& Target)
{
    if (PreparedFor != &Target || Revision != Target.Revision || LayoutVersion != Target.Layout.Version) return false;
    std::copy(Stock.begin(), Stock.end(), Target.Stock.GetData());
    std::copy(Fractions.begin(), Fractions.end(), Target.Fractions.GetData());
    if (Layout.Version)
    {
        std::copy(Bag.begin(), Bag.end(), Target.Bag.GetData());
        Target.Layout = MoveTemp(Layout);
    }
    ++Target.Revision;
    PreparedFor = nullptr;
    return true;
}

GH::Inventory::EChange UGHInventoryComponent::PrepareConstruction(const GH::Stock::FDelta& Cost, FGHStockPayment* Payment) const
{
    return Payment ? Payment->Prepare(Snapshot, Cost) : FGHStockPayment{}.Prepare(Snapshot, Cost);
}

bool UGHInventoryComponent::CommitConstruction(FGHStockPayment&& Payment, int32 ExpectedRevision)
{
    if (!GetOwner()->HasAuthority() || ExpectedRevision != Snapshot.Revision || !Payment.Apply(Snapshot)) return false;
    GetOwner()->ForceNetUpdate();
    return true;
}
