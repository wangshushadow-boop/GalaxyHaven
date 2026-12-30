#include "Inventory/GHBagSlots.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHEquipmentRules.h"
#include <array>
#include <span>
#include <gametools/inventory/slots.hpp>
#include <gametools/inventory/transfer.hpp>

int32 FGHBagSlot::SelectQuantity(int64 Requested, int32 Reserve) const
{
    return gametools::inventory::select_quantity(Count, Requested, Reserve);
}

namespace GH::Pack
{
    namespace Inv = gametools::inventory;
    constexpr EEntry BuiltInTools[] = {EEntry::Blast, EEntry::Winch, EEntry::Chest};

    int32 WearSlot(EEntry Entry)
    {
        const auto* Item = FindItem(Entry);
        return Item ? WearSlot(Item->Slot) : INDEX_NONE;
    }

    static Inv::Slot ReadSlot(const FGHBagSlot& Cell)
    {
        const auto* Item = Cell.Count ? FindItem(Cell.Item()) : nullptr;
        return {Cell.Type, Cell.Count, Cell.InstanceId, Item && Item->bStackable};
    }

    static FGHBagSlot WriteSlot(const Inv::Slot& Cell)
    {
        return Cell.count ? FGHBagSlot(EEntry(Cell.item), Cell.count, Cell.instance) : FGHBagSlot{};
    }

    // 只投影普通格和扩展格，穿戴位的网络下标保持不变。
    static auto ReadBag(const TArray<FGHBagSlot>& Slots)
    {
        std::array<Inv::Slot, Cells + MaxBonusCells> Bag;
        for (int32 I = 0; I < Cells + MaxBonusCells; ++I) Bag[I] = ReadSlot(Slots[BagSlot(I)]);
        return Bag;
    }

    static void WriteBag(TArray<FGHBagSlot>& Slots, std::span<const Inv::Slot> Bag)
    {
        for (int32 I = 0; I < int32(Bag.size()); ++I) Slots[BagSlot(I)] = WriteSlot(Bag[I]);
    }

    static int32 FindFree(const TArray<FGHBagSlot>& Slots, int32 Capacity)
    {
        for (int32 I = 0; I < Capacity; ++I)
        {
            const int32 Index = BagSlot(I);
            if (Slots.IsValidIndex(Index) && !Slots[Index].Count) return Index;
        }
        return INDEX_NONE;
    }
}

int32 FGHBagLayout::BonusSlots() const
{
    return GH::Equipment::BonusSlots(Slots);
}

bool FGHBagLayout::IsBagSlot(int32 Index) const
{
    using namespace GH::Pack;
    return Slots.IsValidIndex(Index) && (Index < Cells ||
        (Index >= Cells + Wearables && Index < Capacity() + Wearables));
}

int32 FGHBagLayout::FreeSlot() const
{
    return GH::Pack::FindFree(Slots, Capacity());
}

int32 FGHBagLayout::EquipmentSource(GH::Pack::EEntry Item) const
{
    const int32 WornSlot = GH::Pack::WearSlot(Item);
    if (!Slots.IsValidIndex(WornSlot)) return INDEX_NONE;
    const auto Matches = [Item](const FGHBagSlot& Slot) { return Slot.Count == 1 && Slot.Item() == Item; };
    if (Matches(Slots[WornSlot])) return WornSlot;
    const int32 Index = Slots.IndexOfByPredicate(Matches);
    return IsBagSlot(Index) ? Index : INDEX_NONE;
}

bool FGHBagLayout::RestoreCapacity()
{
    using namespace GH::Pack;
    if (Slots.Num() != Total) return false;
    const int32 Size = Capacity();
    for (int32 I = Size; I < Cells + MaxBonusCells; ++I)
    {
        if (!Slots[BagSlot(I)].Count) continue;
        auto Next = ReadBag(Slots);
        if (Version >= GH::Inventory::LastRegularVersion ||
            Inv::shrink_slots(Next, Size) != Inv::SlotStatus::Success) return false;
        WriteBag(Slots, Next);
        ++Version;
        break;
    }
    return true;
}

bool FGHBagLayout::ValidSlots() const
{
    using namespace GH::Pack;
    if (!NextInstance || !Materials()) return false;
    for (int32 I = 0; I < Slots.Num(); ++I)
    {
        const auto& Cell = Slots[I];
        if (Cell == FGHBagSlot{}) continue;
        if (Cell.Count <= 0) return false;
        if (IsWearSlot(I))
        {
            if (Cell.Count != 1 || !Cell.InstanceId || WearSlot(Cell.Item()) != I) return false;
            continue;
        }
        if (!IsBagSlot(I)) return false;
        const auto* Item = FindItem(Cell.Item());
        if (!Item && !MakeArrayView(BuiltInTools).Contains(Cell.Item())) return false;
        if (Item && Item->IsWearable() && !Cell.InstanceId) return false;
        if ((!Item || !Item->bStackable) && Cell.Count != 1) return false;
    }
    return true;
}

TOptional<GH::Inventory::FAmounts> FGHBagLayout::Materials() const
{
    using namespace GH::Pack;
    if (Version <= 0 || Slots.Num() != Total) return {};
    GH::Inventory::FAmounts Totals{};
    const int32 Size = Capacity();
    for (int32 I = 0; I < Size; ++I)
    {
        const auto& Slot = Slots[BagSlot(I)];
        if (Slot.Count < 0 || (!Slot.Count) != (Slot.Item() == EEntry::Empty)) return {};
        if (!Slot.Count) continue;
        const auto Item = MaterialIndex(Slot.Item());
        if (Item == GH::Inventory::ResourceCount) continue;
        const int64 Sum = int64(Totals[Item]) + Slot.Count;
        if (Sum > MAX_int32) return {};
        Totals[Item] = int32(Sum);
    }
    return Totals;
}

void FGHBagLayout::Initialize(const GH::Inventory::FAmounts& Totals)
{
    using namespace GH::Pack;
    for (int32 Count : Totals)
        if (Count < 0) return;
    Slots.Init(FGHBagSlot(),Total);
    // 每个初始库存分配独立编号段，丢下和拾回时随装备保存实例编号。
    const FGuid Seed = FGuid::NewGuid();
    NextInstance = (uint64(Seed.A & 0x7fffffff) << 32) + Seed.B + 1;
    constexpr int32 FirstVariantSlot = FirstBuildSlot + UE_ARRAY_COUNT(BuiltInTools);
    static_assert(MaxStarterStacks <= Cells - FirstVariantSlot + HandSlotBase);
    int32 NextVariant = FirstVariantSlot;
    ForEachStarter([this, &NextVariant](const FItemDefinition& Item)
    {
        if (Item.IsVariant())
            Slots[NextVariant++] = FGHBagSlot(Item.Entry, 1, NextInstance++);
        else if (Item.IsWearable())
            Slots[WearSlot(Item.Slot)] = FGHBagSlot(Item.Entry, 1, NextInstance++);
        else
            Slots[HandSlotBase + int32(Item.Hand)] = FGHBagSlot(Item.Entry);
    });
    int32 At = FirstBuildSlot;
    for (const auto Tool : BuiltInTools)
        Slots[At++] = FGHBagSlot(Tool);
    Reconcile(Totals);
}

GH::Inventory::EChange FGHBagLayout::Reconcile(const GH::Inventory::FAmounts& Totals, GH::Pack::EEntry Product)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (Version == MAX_int32) return EChange::Exhausted;
    if (Slots.Num() != Total) return EChange::Invalid;
    if (Product != EEntry::Empty)
    {
        const auto* Item = FindItem(Product);
        if (!Item || Item->bStackable || !Item->IsWearable()) return EChange::Invalid;
        if (Has(Product)) return EChange::Already;
    }
    for (int32 I = GH::Inventory::MaterialCount(); I < GH::Inventory::ResourceCount; ++I)
        if (Totals[I]) return EChange::Invalid;
    Inv::Slot Targets[GH::Inventory::ResourceCount + 1];
    int32 Count = 0;
    for (const auto Item : MaterialEntries())
    {
        Targets[Count] = {uint8(Item), Totals[Count]};
        ++Count;
    }
    if (Product != EEntry::Empty) Targets[Count++] = {uint8(Product), 1, 0, false};
    auto Next = ReadBag(Slots);
    auto Bag = std::span(Next).first(Capacity());
    const auto Result = Inv::reconcile_slots(Bag, {Targets, size_t(Count)});
    if (Result == Inv::SlotStatus::NoCapacity) return EChange::NoSlot;
    if (Result != Inv::SlotStatus::Success) return EChange::Invalid;

    // 只给实际新增的堆编号，原有工具的零编号也要保留。
    uint64 NextId = NextInstance;
    for (int32 I = 0; I < int32(Bag.size()); ++I)
    {
        const auto& Old = Slots[BagSlot(I)];
        if (!Bag[I].count || (Old.Count && Old.Type == Bag[I].item)) continue;
        if (!NextId || NextId == MAX_uint64) return EChange::Exhausted;
        Bag[I].instance = NextId++;
    }
    WriteBag(Slots, Bag);
    NextInstance = NextId;
    ++Version;
    return EChange::Success;
}

// 格间移动和丢到地面共用 GameTools 的移堆规则。整堆保留实例，拆出的新堆单独编号。
GH::Inventory::EChange FGHBagLayout::MoveStack(int32 From, FGHBagSlot* To, int32 Amount)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (Version <= 0 || Version >= GH::Inventory::LastRegularVersion) return EChange::Exhausted;
    if (!IsBagSlot(From) || &Slots[From] == To) return EChange::Invalid;
    auto Source = ReadSlot(Slots[From]);
    auto Target = To ? ReadSlot(*To) : Inv::Slot{};
    const auto Result = Inv::move_slot(Source, Target, Amount);
    if (Result == Inv::SlotStatus::Overflow) return EChange::NoCapacity;
    if (Result != Inv::SlotStatus::Success) return EChange::Invalid;
    if (To && !To->Count && Source.count)
    {
        if (!NextInstance || NextInstance == MAX_uint64) return EChange::Exhausted;
        Target.instance = NextInstance++;
    }
    Slots[From] = WriteSlot(Source);
    if (To) *To = WriteSlot(Target);
    ++Version;
    return EChange::Success;
}

GH::Inventory::EChange FGHBagLayout::Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (Version != ExpectedVersion) return EChange::Stale;
    if (Version >= GH::Inventory::LastRegularVersion) return EChange::Exhausted;
    if (Slots.Num() != Total || From == To ||
        (!IsBagSlot(From) && !IsWearSlot(From)) || (!IsBagSlot(To) && !IsWearSlot(To))) return EChange::Invalid;
    if (!IsWearSlot(From) && !IsWearSlot(To)) return MoveStack(From, &Slots[To], Amount);
    if (Amount != 1) return EChange::Invalid;
    const auto NextCapacity = GH::Equipment::CapacityAfterChange(Slots, From, To);
    if (!NextCapacity) return EChange::Invalid;
    const int32 WornSlot = IsWearSlot(From) ? From : To;
    const int32 Ordinary = IsWearSlot(From) ? To : From;
    auto Next = ReadBag(Slots);
    auto Equipped = ReadSlot(Slots[WornSlot]);
    const auto Result = Inv::exchange_equipped(Next, Equipped, Ordinary < Cells ? Ordinary : Ordinary - Wearables,
        Capacity(), *NextCapacity);
    if (Result == Inv::SlotStatus::NoCapacity) return EChange::NoSlot;
    if (Result != Inv::SlotStatus::Success) return EChange::Invalid;
    Slots[WornSlot] = WriteSlot(Equipped);
    WriteBag(Slots, Next);
    ++Version;
    return EChange::Success;
}

GH::Inventory::EChange FGHBagLayout::Sort(int32 ExpectedVersion)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (Version != ExpectedVersion) return EChange::Stale;
    if (Version >= GH::Inventory::LastRegularVersion) return EChange::Exhausted;
    if (Slots.Num() != Total) return EChange::Invalid;
    auto Next = ReadBag(Slots);
    auto Bag = std::span(Next).first(Capacity());
    if (Inv::sort_slots(Bag) != Inv::SlotStatus::Success) return EChange::Invalid;
    WriteBag(Slots, Bag);
    ++Version;
    return EChange::Success;
}

uint8 FGHBagLayout::Worn() const
{
    using namespace GH::Pack;
    uint8 Mask = 0;
    for (int32 I = 0; I < Wearables && Cells + I < Slots.Num(); ++I)
        if (Slots[Cells+I].Count) Mask |= 1 << I;
    return Mask;
}
