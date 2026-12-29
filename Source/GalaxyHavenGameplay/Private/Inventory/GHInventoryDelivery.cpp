#include "Inventory/GHInventoryComponent.h"
#include <gametools/inventory/slots.hpp>

namespace
{
    constexpr int32 MaxBagCells = GH::Pack::Cells + GH::Pack::MaxBonusCells;

    bool HasDeliveryIds(const FGHBagLayout& Layout, uint64 NewStacks = 0)
    {
        return Layout.NextInstance && Layout.NextInstance <= MAX_uint64 - GH::Inventory::ResourceCount - NewStacks;
    }

    // 每次采集还可能清一次同类堆。试算前为本次写入预留一个版本和每格至多一个新编号。
    bool HasDeliveryBudget(const FGHInventorySnapshot& Bag, int32 Repeated, int32 PendingWrites = 0)
    {
        return Bag.ChangesLeft() > MaxBagCells + 2LL * Repeated + PendingWrites &&
            HasDeliveryIds(Bag.Layout, uint64(PendingWrites) * MaxBagCells);
    }
}

bool FGHInventorySnapshot::NeedsDeliveryCheckAfterWrite(int32 Repeated) const
{
    return !HasDeliveryBudget(*this, Repeated, 1);
}

bool FGHInventorySnapshot::CanDeliver(TConstArrayView<int32> Amounts, uint8 Item, int32 Repeated) const
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    const int32 Left = ChangesLeft();
    if (HasDeliveryBudget(*this, Repeated)) return true;
    if (Left < Repeated || (Repeated && Item >= MaterialCount()) ||
        (Amounts.Num() != MaterialCount() && !(Repeated && !Amounts.Num())) || Layout.Slots.Num() != Total) return false;
    if (CanDeliverByClearing(Amounts, Item, Repeated)) return true;
    if (Left == Repeated && Layout.Version >= Revision) return false;

    // 整理可一次合并多堆，只占一个格位版本。先保留原有逐堆方案，再试算整理后的剩余步骤。
    auto Sorted = *this;
    return Sorted.Layout.Sort(Layout.Version) == EChange::Success && Sorted.CanDeliverByClearing(Amounts, Item, Repeated);
}

bool FGHInventorySnapshot::CanDeliverByClearing(TConstArrayView<int32> Amounts, uint8 Item, int32 Repeated) const
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    using namespace gametools::inventory;
    const int32 Left = ChangesLeft();
    if (!Left || !HasDeliveryIds(Layout))
    {
        // 版本或实例编号接近耗尽时，按实际入包计划检查新堆需要的编号。
        FAmounts Delta{};
        for (int32 I = 0; I < Amounts.Num(); ++I) Delta[I] = Amounts[I];
        if (Repeated)
        {
            if (int64(Delta[Item]) + Repeated > Limit(Item)) return false;
            Delta[Item] += Repeated;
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
    Incoming Gains[ResourceCount];
    size_t Count = 0;
    const auto Entries = MaterialEntries();
    for (int32 I = 0; I < Amounts.Num(); ++I)
        if (Amounts[I]) Gains[Count++] = {uint8(Entries[I]), Amounts[I], Limit(I)};
    const Incoming Units = Repeated ? Incoming{uint8(Entries[Item]), Repeated, Limit(Item)} : Incoming{};
    const auto Needed = required_writes({Bag, Size}, Units, {Gains, Count});
    return (Repeated || Count) && Needed && *Needed <= size_t(Left);
}

GH::Inventory::EChange FGHInventoryReservation::Check(const FGHInventorySnapshot& Bag,
    const FGHInventorySnapshot* BeforeGather) const
{
    using namespace GH::Inventory;
    if (HasDeliveryBudget(Bag, Repeated)) return EChange::Success;
    int32 Left = Repeated;
    if (Left && BeforeGather)
    {
        // 只有本次采集实际入包的目标材料可以使用预留。转移、购买等不抵扣。
        const int32 Gain = Bag.Quantity(Item) - BeforeGather->Quantity(Item);
        Left -= FMath::Clamp(Gain, 0, Left);
    }
    if (Left && !Bag.CanDeliver({}, Item, Left)) return EChange::Exhausted;
    for (const auto Batch : {Delivery, Alternative})
        if (Batch.Num() && !Bag.CanDeliver(Batch, Item, Left)) return EChange::DeliveryBlocked;
    return EChange::Success;
}

int32 FGHInventoryReservation::GatherLimit(const FGHInventorySnapshot& Bag, uint8 Material, int32 Count, int32 Space) const
{
    using namespace GH::Inventory;
    if (!Repeated || Material != Item || Space <= 0 || !NeedsCheckAfterWrite(Bag)) return Count;
    Count = FMath::Min(Count, Space);
    if (Count <= Repeated) return Count;

    // 多采的部分若与在途同类材料争用容量，先检查能否通过后续清理保留整批。
    int32 Safe = Count;
    for (const auto Batch : {Delivery, Alternative})
        if (Item < Batch.Num()) Safe = FMath::Min(Safe, Space - Batch[Item]);
    if (Safe == Count) return Count;
    auto Next = Bag;
    FAmounts Gains{};
    Gains[Item] = Count;
    if (Next.PlanMaterials(Gains) == EChange::Success && Check(Next, &Bag) == EChange::DeliveryBlocked)
        return FMath::Max(Repeated, Safe);
    return Count;
}
