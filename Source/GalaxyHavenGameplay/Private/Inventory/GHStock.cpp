#include "Inventory/GHStock.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHConstruction.h"
#include <gametools/crafting/recipe.hpp>
#include <gametools/inventory/batch.hpp>

int32 FGHInventorySnapshot::StockCount(uint8 Material, EGHShape Shape) const
{
    const int32 Slot = GH::Stock::Index(Material,Shape);
    return Stock.IsValidIndex(Slot) ? Stock[Slot] : 0;
}

int32 FGHInventorySnapshot::MaxStockCraft(uint8 Material, EGHShape Shape) const
{
    GH::Inventory::FAmounts Units{};
    if (Bag.Num() != GH::Inventory::ResourceCount || Stock.Num() != GH::Stock::SlotCount ||
        !GH::Stock::GetIngredients(Material,Shape,Units)) return 0;
    const int32 Current = StockCount(Material,Shape);
    if (Current < 0 || Current >= GH::Stock::Capacity) return 0;
    int32 Count = GH::Stock::Capacity - Current;
    for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I)
        if (Units[I]) Count = FMath::Min(Count,Bag[I] / Units[I]);
    return FMath::Max(0,Count);
}

bool FGHInventorySnapshot::PlanStockCraft(uint8 Material, EGHShape Shape, int32 Count)
{
    using namespace gametools::crafting;
    using namespace GH::Inventory;
    FAmounts Units{};
    if (Count <= 0 || Count > MaxStockCraft(Material,Shape) ||
        !GH::Stock::GetIngredients(Material,Shape,Units)) return false;
    Ingredient Inputs[ResourceCount]{};
    size_t Size = 0;
    int32 Available[ResourceCount+1]{};
    for (int32 I = 0; I < ResourceCount; ++I)
    {
        if (Units[I]) Inputs[Size++] = {uint32(I),Units[I]};
        Available[I] = Bag[I];
    }
    // 配方末项始终为专用仓内的一档，成品不能冲抵本次原料。
    const int32 Slot = GH::Stock::Index(Material,Shape);
    Available[ResourceCount] = Stock[Slot];
    const Ingredient Result[]{{ResourceCount,1}};
    RecipeLine Lines[ResourceCount+1]{};
    const auto Plan = plan_recipe({Inputs,Size},Result,Count,Available,Lines);
    if (Plan.status != RecipeStatus::Success) return false;
    FAmounts Deltas{};
    for (int32 I = 0; I < ResourceCount; ++I) Deltas[I] = -Lines[I].consume;
    if (!PlanMaterials(Deltas)) return false;
    Stock[Slot] += Lines[ResourceCount].produce;
    return true;
}

bool FGHInventorySnapshot::PlanConstruction(const GH::Building::FConstructionCost& Cost)
{
    using namespace GH::Inventory;
    if (Revision <= 0 || Revision == MAX_int32 || !Cost.HasCharge() ||
        Stock.Num() != GH::Stock::SlotCount || Fractions.Num() != ResourceCount) return false;
    TArray<int32> NewStock = Stock;
    GH::Stock::FCounts Limits;
    Limits.fill(GH::Stock::Capacity);
    for (const int32 Change : Cost.Changes)
        if (Change > 0) return false;
    using namespace gametools::inventory;
    if (apply_batch({NewStock.GetData(),size_t(NewStock.Num())}, Cost.Changes, Limits) != BatchStatus::Success)
        return false;

    TArray<int32> Remainders = Fractions;
    FAmounts Gains{};
    constexpr int64 Scale = GH::Stock::UnitsPerItem;
    for (int32 I = 0; I < ResourceCount; ++I)
    {
        const int64 Amount = Cost.Returns[I];
        if (Amount < 0 || Amount > int64(MAX_int32)*Scale || Fractions[I] < 0 || Fractions[I] >= Scale) return false;
        Gains[I] = int32((Amount + Fractions[I]) / Scale);
        Remainders[I] = int32((Amount + Fractions[I]) % Scale);
    }
    // 仅改仓库或小数余额时，背包布局和格位版本保持不变。
    if (Gains == FAmounts{}) ++Revision;
    else if (!PlanMaterials(Gains)) return false;
    Stock = MoveTemp(NewStock);
    Fractions = MoveTemp(Remainders);
    return true;
}

bool UGHInventoryComponent::ApplyConstruction(const GH::Building::FConstructionCost& Cost,
    int32 ExpectedRevision, FText& Error)
{
    FGHInventorySnapshot Next = Snapshot;
    if (Next.Revision != ExpectedRevision)
    {
        Error = INVTEXT("库存已更新，请重新确认");
        return false;
    }
    if (!Next.PlanConstruction(Cost))
    {
        Error = INVTEXT("方材不足或原料背包已满");
        return false;
    }
    return CommitSnapshot(MoveTemp(Next),ExpectedRevision,Snapshot.Layout.Version);
}
