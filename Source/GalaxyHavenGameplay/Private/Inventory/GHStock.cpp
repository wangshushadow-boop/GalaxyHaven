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

    // 未同步时使用空库存报价，只展示费用。
    using namespace gametools::crafting;
    static constexpr FAmounts Empty{};
    const int32 Current = Source.StockCount(Material,Shape);
    const bool bReady = Totals && Source.Stock.Num() == GH::Stock::SlotCount &&
        Current >= 0 && Current <= GH::Stock::Capacity;
    GH::Stock::FCraftQuote Quote;
    const auto Plan = quote_batches(Units, Totals ? *Totals : Empty, Count, 1,
        bReady ? GH::Stock::Capacity - Current : 0, Quote.Cost);
    if (!bReady) return Quote;
    if (Source.ChangesLeft() <= 0) Quote.Status = EChange::Exhausted;
    else if (Source.Revision <= 0 || Source.Layout.Version <= 0) Quote.Status = EChange::Stale;
    else
    {
        Quote.Maximum = Plan.maximum;
        if (Plan.status == RecipeStatus::Success) Quote.Status = EChange::Success;
        else if (Plan.status == RecipeStatus::NoCapacity) Quote.Status = EChange::NoCapacity;
        else if (Plan.status == RecipeStatus::InsufficientMaterials) Quote.Status = EChange::Insufficient;
    }
    return Quote;
}

GH::Stock::FCraftQuote FGHInventorySnapshot::QuoteStockCraft(uint8 Material, EGHShape Shape, int32 Count,
    const FGHInventoryReservation& Pending) const
{
    using GH::Inventory::EChange;
    auto Quote = QuoteCraft(*this,Layout.Materials(),Material,Shape,Count);
    if (!Quote.Maximum || !Pending.NeedsCheckAfterWrite(*this)) return Quote;

    // 同一批只写一次。加工更多可能恰好清掉整堆，为交付腾格，因此分别检查上限和选中数量。
    const auto Check = [&](int32 Amount)
    {
        auto Next = *this;
        const auto Result = Next.PlanStockCraft(Material, Shape, Amount);
        return Result == EChange::Success ? Pending.Check(Next) : Result;
    };
    const auto Limit = Check(Quote.Maximum);
    if (Limit != EChange::Success)
    {
        // 整堆清空后，同类交付可能需要新实例。少做一批就能保留所有原料种类。
        const int32 Partial = Quote.Maximum - 1;
        Quote.Maximum = Partial && Check(Partial) == EChange::Success ? Partial : 0;
        if (Quote.Status == EChange::Success && Count > Quote.Maximum) Quote.Status = Limit;
    }
    if (Count < Quote.Maximum) Quote.Status = Check(Count);
    return Quote;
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

bool UGHInventoryComponent::CommitConstruction(FGHStockPayment&& Payment, TFunctionRef<bool()> Authorized)
{
    using GH::Inventory::EChange;
    if (!GetOwner()->HasAuthority() || ChangeInventory([&]
    {
        // 碎片生成和交付预留都可能触发同步回调。付款仍须属于原角色和原库存版本。
        return IsValid(this) && Authorized() && Payment.Apply(Snapshot) ? EChange::Success : EChange::Stale;
    }) != EChange::Success) return false;
    GetOwner()->ForceNetUpdate();
    return true;
}
