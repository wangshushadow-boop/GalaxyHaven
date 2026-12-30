#include "Inventory/GHInventoryComponent.h"
#include <numeric>
#include <gametools/crafting/order.hpp>
#include <gametools/inventory/slots.hpp>

namespace
{
    constexpr int32 MaxBagCells = GH::Pack::Cells + GH::Pack::MaxBonusCells;

    std::span<const int32> Quantities(TConstArrayView<int32> Items)
    {
        return {Items.GetData(), size_t(Items.Num())};
    }

    int64 GatherWrites(const GH::Inventory::FAmounts& Gather)
    {
        return std::accumulate(Gather.begin(), Gather.end(), int64{0});
    }

    bool HasDeliveryIds(const FGHBagLayout& Layout, uint64 NewStacks = 0)
    {
        return Layout.NextInstance && Layout.NextInstance <= MAX_uint64 - GH::Inventory::ResourceCount - NewStacks;
    }

    // 每次采集至多清一次同类堆。每个额外工单都预留一笔写入和重新腾空背包的余量。
    bool HasDeliveryBudget(const FGHInventorySnapshot& Bag, int64 Gather, int32 Extra = 0, int32 PendingWrites = 0)
    {
        return Bag.ChangesLeft() > MaxBagCells + 2 * Gather + PendingWrites + int64(Extra) * (MaxBagCells + 1) &&
            HasDeliveryIds(Bag.Layout, (uint64(PendingWrites) + Extra) * MaxBagCells + Gather);
    }
}

bool FGHInventorySnapshot::NeedsDeliveryCheckAfterWrite() const
{
    return !HasDeliveryBudget(*this, 0, 0, 1);
}

bool FGHInventorySnapshot::CanDeliver(TConstArrayView<int32> Amounts, const GH::Inventory::FAmounts& Gather,
    int32 Extra) const
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    const int64 Repeated = GatherWrites(Gather);
    if (HasDeliveryBudget(*this, Repeated, Extra)) return true;
    const int64 Left = int64(ChangesLeft()) - Extra;
    if (Left < Repeated || (Amounts.Num() != MaterialCount() && !(Repeated && !Amounts.Num())) ||
        Layout.Slots.Num() != Total) return false;
    if (CanDeliverByClearing(Amounts, Gather, Extra)) return true;
    if (Left == Repeated && Layout.Version >= Revision) return false;

    // 整理可一次合并多堆，只占一个格位版本。先保留原有逐堆方案，再试算整理后的剩余步骤。
    auto Sorted = *this;
    return Sorted.Layout.Sort(Layout.Version) == EChange::Success && Sorted.CanDeliverByClearing(Amounts, Gather, Extra);
}

bool FGHInventorySnapshot::CanDeliverByClearing(TConstArrayView<int32> Amounts,
    const GH::Inventory::FAmounts& Gather, int32 Extra) const
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    using namespace gametools::inventory;
    const int64 Left = int64(ChangesLeft()) - Extra;
    const int64 Repeated = GatherWrites(Gather);
    if (Left < Repeated) return false;
    if (!Left || !HasDeliveryIds(Layout, Repeated))
    {
        // 版本或实例编号接近耗尽时，按实际入包计划检查新堆需要的编号。
        FAmounts Delta = Gather;
        for (int32 I = 0; I < Amounts.Num(); ++I)
        {
            if (int64(Delta[I]) + Amounts[I] > Limit(I)) return false;
            Delta[I] += Amounts[I];
        }
        FGHBagLayout Candidate;
        return PrepareMaterials(Layout.Materials(), Delta, EGrant::Delivery, Candidate) == EChange::Success;
    }

    // 只考察能清理的普通格和空格。穿戴格、锁定的扩展格和固定建造工具不能用于交付。
    Slot Bag[MaxBagCells];
    size_t Size = 0;
    const int32 Capacity = Layout.Capacity();
    for (int32 I = 0; I < Capacity; ++I)
    {
        const auto& Cell = Layout.Slots[BagSlot(I)];
        if (!Cell.Count || CanDrop(Cell.Item()))
            Bag[Size++] = {Cell.Type, Cell.Count, Cell.InstanceId, MaterialIndex(Cell.Item()) != ResourceCount};
    }
    Incoming Gains[ResourceCount], Units[ResourceCount];
    size_t Count = 0, UnitCount = 0;
    const auto Entries = MaterialEntries();
    for (int32 I = 0; I < MaterialCount(); ++I)
    {
        if (Amounts.Num() && Amounts[I]) Gains[Count++] = {uint8(Entries[I]), Amounts[I], Limit(I)};
        if (Gather[I]) Units[UnitCount++] = {uint8(Entries[I]), Gather[I], Limit(I)};
    }
    const auto Needed = required_writes({Bag, Size}, {Units, UnitCount}, {Gains, Count});
    return (UnitCount || Count) && Needed && *Needed <= size_t(Left);
}

bool FGHInventoryReservation::NeedsCheckAfterWrite(const FGHInventorySnapshot& Bag) const
{
    const int64 Repeated = GatherWrites(Gather);
    return (Repeated || !Orders.IsEmpty()) &&
        !HasDeliveryBudget(Bag, Repeated, FMath::Max(0, Orders.Num() - 1), 1);
}

GH::Inventory::EChange FGHInventoryReservation::Check(const FGHInventorySnapshot& Bag,
    const FGHInventorySnapshot* BeforeGather) const
{
    using namespace GH::Inventory;
    const int32 Extra = FMath::Max(0, Orders.Num() - 1);
    if (HasDeliveryBudget(Bag, GatherWrites(Gather), Extra)) return EChange::Success;
    FAmounts Left = Gather;
    if (BeforeGather)
    {
        // 只有本次采集实际入包的目标材料可以使用预留。转移、购买等不抵扣。
        for (int32 I = 0; I < MaterialCount(); ++I)
            if (Left[I]) Left[I] -= FMath::Clamp(Bag.Quantity(I) - BeforeGather->Quantity(I), 0, Left[I]);
    }
    if (GatherWrites(Left) && !Bag.CanDeliver({}, Left)) return EChange::Exhausted;
    if (Orders.IsEmpty()) return EChange::Success;
    if (Orders.Num() == 1)
    {
        for (const auto Batch : {Orders[0].Delivery, Orders[0].Alternative})
            if (Batch.Num() && !Bag.CanDeliver(Batch, Left)) return EChange::DeliveryBlocked;
        return EChange::Success;
    }

    // 临近耗尽时合并各工单的最坏交付量，除最后一笔外均要保留普通写入版本。
    FAmounts Combined{};
    const int32 Count = MaterialCount();
    for (const auto& Batch : Orders)
        if (!gametools::crafting::reserve_delivery({Combined.data(), size_t(Count)},
            Quantities(Batch.Delivery), Quantities(Batch.Alternative))) return EChange::DeliveryBlocked;
    return Bag.CanDeliver(MakeArrayView(Combined.data(), Count), Left, Extra) ?
        EChange::Success : EChange::DeliveryBlocked;
}

int32 FGHInventoryReservation::GatherLimit(const FGHInventorySnapshot& Bag, uint8 Material, int32 Count, int32 Space) const
{
    using namespace GH::Inventory;
    const int32 Repeated = Material < ResourceCount ? Gather[Material] : 0;
    if (!Repeated || Space <= 0 || !NeedsCheckAfterWrite(Bag)) return Count;
    Count = FMath::Min(Count, Space);
    if (Count <= Repeated) return Count;

    // 多采的部分若与在途同类材料争用容量，先检查能否通过后续清理保留整批。
    int64 Held = 0;
    for (const auto& Batch : Orders)
        Held += gametools::crafting::delivery_bound(Quantities(Batch.Delivery), Quantities(Batch.Alternative), Material);
    if (Space - Held >= Count) return Count;
    auto Next = Bag;
    FAmounts Gains{};
    Gains[Material] = Count;
    if (Next.PlanMaterials(Gains) == EChange::Success && Check(Next, &Bag) == EChange::DeliveryBlocked)
        return int32(FMath::Max<int64>(Repeated, Space - Held));
    return Count;
}
