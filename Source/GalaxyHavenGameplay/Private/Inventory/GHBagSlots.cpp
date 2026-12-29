#include "Inventory/GHBagSlots.h"
#include "Inventory/GHItemCatalog.h"
#include <gametools/equipment/loadout.hpp>
#include <gametools/inventory/slots.hpp>
#include <gametools/inventory/transfer.hpp>

int32 FGHBagSlot::SelectQuantity(int64 Requested, int32 Reserve) const
{
    return gametools::inventory::select_quantity(Count, Requested, Reserve);
}

namespace GH::Pack
{
    namespace Inv = gametools::inventory;

    static Inv::Slot ReadSlot(const FGHBagSlot& Cell)
    {
        return {Cell.Type, Cell.Count, Cell.InstanceId, MaterialIndex(Cell.Item()) != Inventory::ResourceCount};
    }

    static FGHBagSlot WriteSlot(const Inv::Slot& Cell)
    {
        return Cell.count ? FGHBagSlot(EEntry(Cell.item), Cell.count, Cell.instance) : FGHBagSlot{};
    }

    // 只投影普通格和扩展格，穿戴位的网络下标保持不变。
    static auto ReadBag(const TArray<FGHBagSlot>& Slots)
    {
        std::array<Inv::Slot,Cells + BonusCells> Bag;
        for (int32 I = 0; I < Cells + BonusCells; ++I) Bag[I] = ReadSlot(Slots[BagSlot(I)]);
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

    static bool CanChangeEquipment(const TArray<FGHBagSlot>& Slots, int32 From, int32 To)
    {
        using namespace gametools::equipment;
        if (!ItemCatalogVersion()) return false;
        Item Equipped[Wearables];
        size_t Count = 0;
        for (int32 I = 0; I < Wearables; ++I)
        {
            const auto& Cell = Slots[Cells + I];
            if (!Cell.Count) continue;
            if (Cell.Count != 1 || WearSlot(Cell.Item()) != Cells + I) return false;
            Equipped[Count++] = {Cell.InstanceId, uint64(1) << I};
        }
        const bool bEquip = IsWearSlot(To);
        if (bEquip ? WearSlot(Slots[From].Item()) != To : Slots[To].Count != 0) return false;
        const Request Change{bEquip ? Action::Equip : Action::Unequip,
            {Slots[From].InstanceId, bEquip ? uint64(1) << (To - Cells) : 0}};
        std::uint64_t Removed[1]{};
        const auto Plan = plan_change({Equipped,Count}, (1u << Wearables) - 1, Change, Removed);
        const auto& Previous = Slots[bEquip ? To : From];
        return Plan.status == Status::Success && Plan.count == size_t(Previous.Count) &&
            Removed[0] == Previous.InstanceId;
    }
}

bool FGHBagLayout::SurveyEquipped() const
{
    using namespace GH::Pack;
    const int32 Index = WearSlot(EEntry::Pack);
    return Slots.IsValidIndex(Index) && Slots[Index].Item() == EEntry::SurveyPack && Slots[Index].Count == 1;
}

int32 FGHBagLayout::Capacity() const
{
    using namespace GH::Pack;
    return SurveyEquipped() ? Cells + BonusCells : Cells;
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
    InitializeEquipment(*this);
    int32 At = FirstBuildSlot;
    for (const auto Tool : {EEntry::Blast, EEntry::Winch, EEntry::Chest})
        Slots[At++] = FGHBagSlot(Tool);
    Reconcile(Totals);
}

GH::Inventory::EChange FGHBagLayout::Reconcile(const GH::Inventory::FAmounts& Totals, bool bCraftSurveyPack)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (Version == MAX_int32) return EChange::Exhausted;
    if (Slots.Num() != Total) return EChange::Invalid;
    if (bCraftSurveyPack && Has(EEntry::SurveyPack)) return EChange::Already;
    Inv::Slot Targets[GH::Inventory::ResourceCount + 1];
    int32 Count = 0;
    for (const auto Item : MaterialEntries)
    {
        Targets[Count] = {uint8(Item), Totals[Count]};
        ++Count;
    }
    if (bCraftSurveyPack) Targets[Count++] = {uint8(EEntry::SurveyPack), 1, 0, false};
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

GH::Inventory::EChange FGHBagLayout::Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (Version != ExpectedVersion) return EChange::Stale;
    if (Version >= GH::Inventory::LastRegularVersion) return EChange::Exhausted;
    if (Slots.Num() != Total || From == To ||
        (!IsBagSlot(From) && !IsWearSlot(From)) || (!IsBagSlot(To) && !IsWearSlot(To))) return EChange::Invalid;
    auto& A = Slots[From];
    auto& B = Slots[To];
    if (IsWearSlot(From) || IsWearSlot(To))
    {
        if (Amount != 1 || A.Count != 1 || (IsWearSlot(From) && IsWearSlot(To)) ||
            !CanChangeEquipment(Slots,From,To)) return EChange::Invalid;
        const int32 WornSlot = IsWearSlot(From) ? From : To;
        const int32 Ordinary = IsWearSlot(From) ? To : From;
        if (Slots[WornSlot].Item() == EEntry::SurveyPack)
        {
            // 卸下的背包也占一个格，先放入候选再试算缩容。
            auto Next = ReadBag(Slots);
            Next[Ordinary < Cells ? Ordinary : Ordinary - Wearables] = ReadSlot(Slots[WornSlot]);
            const auto Result = Inv::shrink_slots(Next, Cells);
            if (Result == Inv::SlotStatus::NoCapacity) return EChange::NoSlot;
            if (Result != Inv::SlotStatus::Success) return EChange::Invalid;
            Slots[WornSlot] = Slots[Ordinary];
            WriteBag(Slots, Next);
        }
        else Swap(A,B);
    }
    else
    {
        auto Source = ReadSlot(A);
        auto Target = ReadSlot(B);
        const auto Result = Inv::move_slot(Source, Target, Amount);
        if (Result == Inv::SlotStatus::Overflow) return EChange::NoCapacity;
        if (Result != Inv::SlotStatus::Success) return EChange::Invalid;
        if (!B.Count && Source.count)
        {
            if (!NextInstance || NextInstance == MAX_uint64) return EChange::Exhausted;
            Target.instance = NextInstance++;
        }
        A = WriteSlot(Source);
        B = WriteSlot(Target);
    }
    ++Version;
    return EChange::Success;
}

bool FGHBagLayout::Sort(int32 ExpectedVersion)
{
    using namespace GH::Pack;
    if (Version != ExpectedVersion || Version >= GH::Inventory::LastRegularVersion || Slots.Num() != Total) return false;
    auto Next = ReadBag(Slots);
    auto Bag = std::span(Next).first(Capacity());
    if (Inv::sort_slots(Bag) != Inv::SlotStatus::Success) return false;
    WriteBag(Slots, Bag);
    ++Version;
    return true;
}

uint8 FGHBagLayout::Worn() const
{
    using namespace GH::Pack;
    uint8 Mask = 0;
    for (int32 I = 0; I < Wearables && Cells + I < Slots.Num(); ++I)
        if (Slots[Cells+I].Count) Mask |= 1 << I;
    return Mask;
}
