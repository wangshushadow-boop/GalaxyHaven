#include "Inventory/GHBagSlots.h"
#include <gametools/attributes/value.hpp>
#include <gametools/equipment/loadout.hpp>

namespace GH::Pack
{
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
    using namespace gametools::attributes;
    if (!SurveyEquipped()) return Cells;
    constexpr Modifier Modifiers[]{{ModifierKind::Flat,BonusCells}};
    return evaluate(Cells, Modifiers, Cells, Cells + BonusCells).value;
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

void FGHBagLayout::Initialize(const TArray<int32>& Totals)
{
    using namespace GH::Pack;
    Slots.Init(FGHBagSlot(),Total);
    // 每个初始库存分配独立编号段，丢下和拾回时随装备保存实例编号。
    const FGuid Seed = FGuid::NewGuid();
    NextInstance = (uint64(Seed.A & 0x7fffffff) << 32) + Seed.B + 1;
    int32 At = 6;
    for (int32 I = int32(EEntry::Dig); I <= int32(EEntry::Gun); ++I) Slots[At++] = FGHBagSlot(EEntry(I));
    Slots[At++] = FGHBagSlot(EEntry::Sword);
    Slots[At++] = FGHBagSlot(EEntry::Bow);
    for (int32 I = int32(EEntry::Foundation); I <= int32(EEntry::Block); ++I) Slots[At++] = FGHBagSlot(EEntry(I));
    Slots[At++] = FGHBagSlot(EEntry::Chest);
    for (int32 I = 0; I < Wearables; ++I)
        Slots[Cells+I] = FGHBagSlot(EEntry(int32(EEntry::Helmet) + I),1,NextInstance++);
    Reconcile(Totals);
}

bool FGHBagLayout::Reconcile(const TArray<int32>& Totals, bool bMergeStacks)
{
    using namespace GH::Pack;
    if (Version == MAX_int32 || Slots.Num() != Total || Totals.Num() > GH::Inventory::ResourceCount) return false;
    // 先在副本中扣完所有材料，腾出的格子可以容纳同笔入库的产物。
    auto Next = Slots;
    const int32 Limit = Capacity();
    GH::Inventory::FAmounts Left{};
    GH::Inventory::FAmounts First;
    First.fill(INDEX_NONE);
    for (int32 I = 0; I < Totals.Num(); ++I)
    {
        if (Totals[I] < 0) return false;
        Left[I] = Totals[I];
    }
    for (int32 I = 0; I < Limit; ++I)
    {
        const int32 Index = BagSlot(I);
        auto& Slot = Next[Index];
        const auto Material = MaterialIndex(Slot.Item());
        if (Material == GH::Inventory::ResourceCount) continue;
        Slot.Count = FMath::Min(Left[Material],Slot.Count);
        Left[Material] -= Slot.Count;
        if (!Slot.Count) Slot = {};
        else if (First[Material] == INDEX_NONE) First[Material] = Index;
    }
    for (int32 I = 0; I < Totals.Num(); ++I)
    {
        if (Left[I] && First[I] != INDEX_NONE)
        {
            Next[First[I]].Count += Left[I];
            Left[I] = 0;
        }
    }
    for (int32 I = 0; I < Totals.Num(); ++I)
    {
        if (!Left[I]) continue;
        int32 Index = FindFree(Next,Limit);
        // 采矿沿用合并重复堆让位的规则。工单领取时保持玩家拆分的格位。
        if (Index == INDEX_NONE && bMergeStacks)
        {
            for (int32 J = 0; J < Limit; ++J)
            {
                const int32 Here = BagSlot(J);
                const auto Material = MaterialIndex(Next[Here].Item());
                if (Material == GH::Inventory::ResourceCount || First[Material] == INDEX_NONE ||
                    Here == First[Material]) continue;
                Next[First[Material]].Count += Next[Here].Count;
                Index = Here;
                break;
            }
        }
        if (Index == INDEX_NONE) return false;
        Next[Index] = FGHBagSlot(MaterialEntries[I],Left[I]);
    }
    Slots = MoveTemp(Next);
    ++Version;
    return true;
}

bool FGHBagLayout::Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion)
{
    using namespace GH::Pack;
    if (Version != ExpectedVersion || Version == MAX_int32 || Slots.Num() != Total || From == To || Amount <= 0 ||
        (!IsBagSlot(From) && !IsWearSlot(From)) || (!IsBagSlot(To) && !IsWearSlot(To))) return false;
    auto& A = Slots[From];
    auto& B = Slots[To];
    if (Amount > A.Count) return false;
    if (IsWearSlot(From) || IsWearSlot(To))
    {
        if (Amount != 1 || A.Count != 1 || (IsWearSlot(From) && IsWearSlot(To)) ||
            !CanChangeEquipment(Slots,From,To)) return false;
        auto Next = Slots;
        Swap(Next[From],Next[To]);
        // 先放入换下的装备，再收拢失效的扩展格。全过程可以无损拒绝。
        if (Next[WearSlot(EEntry::Pack)].Item() != EEntry::SurveyPack)
        {
            for (int32 I = Cells + Wearables; I < Total; ++I)
            {
                if (!Next[I].Count) continue;
                const int32 Empty = FindFree(Next,Cells);
                if (Empty == INDEX_NONE) return false;
                Swap(Next[I],Next[Empty]);
            }
        }
        Slots = MoveTemp(Next);
    }
    else if (MaterialIndex(A.Item()) == GH::Inventory::ResourceCount || (B.Count && A.Type != B.Type))
    {
        if (Amount != A.Count) return false;
        Swap(A,B);
    }
    else
    {
        if (Amount > MAX_int32 - B.Count) return false;
        B.Type = A.Type;
        B.Count += Amount;
        A.Count -= Amount;
        if (!A.Count) A = {};
    }
    ++Version;
    return true;
}

bool FGHBagLayout::Sort(int32 ExpectedVersion)
{
    using namespace GH::Pack;
    if (Version != ExpectedVersion || Version == MAX_int32 || Slots.Num() != Total) return false;
    TArray<FGHBagSlot> Items;
    const int32 Limit = Capacity();
    for (int32 I = 0; I < Limit; ++I)
    {
        const auto Slot = Slots[BagSlot(I)];
        if (!Slot.Count) continue;
        auto* Match = MaterialIndex(Slot.Item()) != GH::Inventory::ResourceCount ?
            Items.FindByPredicate([Slot](const FGHBagSlot& Other){ return Other.Type == Slot.Type; }) : nullptr;
        if (Match) Match->Count += Slot.Count;
        else Items.Add(Slot);
    }
    Items.Sort([](const FGHBagSlot& A, const FGHBagSlot& B){ return A.Type < B.Type; });
    for (int32 I = 0; I < Limit; ++I) Slots[BagSlot(I)] = Items.IsValidIndex(I) ? Items[I] : FGHBagSlot();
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
