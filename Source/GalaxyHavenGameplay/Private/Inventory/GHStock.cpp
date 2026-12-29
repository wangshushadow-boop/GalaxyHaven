#include "Inventory/GHStock.h"
#include "Inventory/GHInventoryComponent.h"
#include <gametools/inventory/batch.hpp>
#include <gametools/crafting/recipe.hpp>
#include <algorithm>

int32 FGHInventorySnapshot::StockCount(uint8 Material, EGHShape Shape) const
{
    const int32 Slot = GH::Stock::Index(Material,Shape);
    return Stock.IsValidIndex(Slot) ? Stock[Slot] : 0;
}

static GH::Stock::FCraftQuote QuoteCraft(const FGHInventorySnapshot& Source,
    const TOptional<GH::Inventory::FAmounts>& Totals, uint8 Material, EGHShape Shape, int32 Count)
{
    using namespace GH::Inventory;
    FAmounts Units{};
    if (Count <= 0 || Count > GH::Stock::Capacity || !GH::Stock::GetIngredients(Material,Shape,Units)) return {};

    // 缺料、满仓或背包尚未同步时，面板仍需显示整批用料。
    GH::Stock::FCraftQuote Quote;
    for (int32 I = 0; I < ResourceCount; ++I)
    {
        const int64 Amount = int64(Units[I]) * Count;
        if (Amount > MAX_int32) return {};
        Quote.Cost[I] = int32(Amount);
    }
    if (!Totals || Source.Stock.Num() != GH::Stock::SlotCount) return Quote;
    const int32 Current = Source.StockCount(Material,Shape);
    if (Current < 0 || Current > GH::Stock::Capacity) return Quote;
    const int32 Room = GH::Stock::Capacity - Current;
    Quote.Maximum = gametools::crafting::max_batches(Units, *Totals, 1, Room);
    if (Count > Room) Quote.Status = EChange::NoCapacity;
    else if (Count > Quote.Maximum) Quote.Status = EChange::Insufficient;
    else Quote.Status = EChange::Success;
    return Quote;
}

GH::Stock::FCraftQuote FGHInventorySnapshot::QuoteStockCraft(uint8 Material, EGHShape Shape, int32 Count) const
{
    return QuoteCraft(*this,Layout.Materials(),Material,Shape,Count);
}

GH::Inventory::EChange FGHInventorySnapshot::PlanStockCraft(uint8 Material, EGHShape Shape, int32 Count)
{
    using namespace GH::Inventory;
    const auto Totals = Layout.Materials();
    auto Quote = QuoteCraft(*this,Totals,Material,Shape,Count);
    if (Quote.Status != EChange::Success) return Quote.Status;
    for (int32& Amount : Quote.Cost) Amount = -Amount;
    const auto Result = PrepareMaterials(Totals, Quote.Cost, EGrant::Materials, Layout);
    if (Result != EChange::Success) return Result;
    Stock[GH::Stock::Index(Material,Shape)] += Count;
    ++Revision;
    return EChange::Success;
}

GH::Inventory::EChange FGHStockPayment::Prepare(const FGHInventorySnapshot& Source, const GH::Stock::FDelta& Cost)
{
    using namespace GH::Inventory;
    using namespace gametools::inventory;
    PreparedFor = nullptr;
    if (Source.Revision <= 0 || Source.Layout.Version <= 0) return EChange::Stale;
    if (Source.Revision >= LastRegularVersion) return EChange::Exhausted;
    if (!Cost.HasCharge() || Source.Stock.Num() != GH::Stock::SlotCount ||
        Source.Fractions.Num() != MaterialCount()) return EChange::Invalid;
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
        if (I >= Source.Fractions.Num())
        {
            if (Amount) return EChange::Invalid;
            continue;
        }
        const int32 Previous = Source.Fractions[I];
        if (Amount < 0 || Amount > int64(MAX_int32)*Scale || Previous < 0 || Previous >= Scale) return EChange::Invalid;
        Gains[I] = int32((Amount + Previous) / Scale);
        Fractions[I] = int32((Amount + Previous) % Scale);
    }
    Layout = {};
    if (Gains != FAmounts{})
    {
        const auto Result = Source.PrepareMaterials(Source.Layout.Materials(), Gains, EGrant::Materials, Layout);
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
    std::copy_n(Fractions.begin(), Target.Fractions.Num(), Target.Fractions.GetData());
    if (Layout.Version) Target.Layout = MoveTemp(Layout);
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
    using GH::Inventory::EChange;
    if (!GetOwner()->HasAuthority() || ExpectedRevision != Snapshot.Revision || ChangeInventory([&]
    {
        return Payment.Apply(Snapshot) ? EChange::Success : EChange::Stale;
    }) != EChange::Success) return false;
    GetOwner()->ForceNetUpdate();
    return true;
}
