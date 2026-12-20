#include "Inventory/GHBagSlots.h"
#include "Inventory/GHBagReconcile.h"
#include "Inventory/GHItemCatalog.h"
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
    InitializeEquipment(*this);
    int32 At = FirstBuildSlot;
    // 旧拆除工具已并入钻机。保留后续物品的初始槽号，空位可自由使用。
    for (int32 I = int32(EEntry::Foundation); I <= int32(EEntry::Block); ++I, ++At)
        if (EEntry(I) != EEntry::Dismantle) Slots[At] = FGHBagSlot(EEntry(I));
    Slots[At++] = FGHBagSlot(EEntry::Chest);
    Reconcile(Totals);
}

bool FGHBagLayout::Reconcile(const TArray<int32>& Totals)
{
    return GH::Pack::ReconcileMaterials(*this,Totals,false);
}

bool GH::Pack::ReconcileMaterials(FGHBagLayout& Layout, const TArray<int32>& Totals, bool bCraftSurveyPack)
{
    if (Layout.Version == MAX_int32 || Layout.Slots.Num() != Total || Totals.Num() > GH::Inventory::ResourceCount) return false;
    // 先在副本中扣完所有材料，腾出的格子可以容纳同笔入库的产物。
    auto Next = Layout.Slots;
    uint64 NextId = Layout.NextInstance;
    const int32 Limit = Layout.Capacity();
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
    const auto Insert = [&](EEntry Item, int32 Count)
    {
        const int32 Index = FindFree(Next,Limit);
        if (Index == INDEX_NONE || !NextId || NextId == MAX_uint64) return false;
        Next[Index] = FGHBagSlot(Item,Count,NextId++);
        return true;
    };
    // 已有材料原地补充，新材料只使用空格。保留玩家拆开的堆，直到主动合并或整理。
    for (int32 I = 0; I < Totals.Num(); ++I)
    {
        if (!Left[I]) continue;
        if (First[I] != INDEX_NONE) Next[First[I]].Count += Left[I];
        else if (!Insert(MaterialEntries[I],Left[I])) return false;
    }
    if (bCraftSurveyPack && !Insert(EEntry::SurveyPack,1)) return false;
    Layout.Slots = MoveTemp(Next);
    Layout.NextInstance = NextId;
    ++Layout.Version;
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
        const int32 PackSlot = WearSlot(EEntry::Pack);
        if (!Next.IsValidIndex(PackSlot)) return false;
        if (Next[PackSlot].Item() != EEntry::SurveyPack)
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
    else if (MaterialIndex(A.Item()) == GH::Inventory::ResourceCount || (B.Count && A.Type != B.Type) ||
        (!B.Count && Amount == A.Count))
    {
        if (Amount != A.Count) return false;
        Swap(A,B);
    }
    else
    {
        if (Amount > MAX_int32 - B.Count) return false;
        // 分类布局按堆跟踪物品。整堆移动保留编号，合并保留目标编号，只有拆出新堆才分配。
        if (!B.Count)
        {
            if (!NextInstance || NextInstance == MAX_uint64) return false;
            B.InstanceId = NextInstance++;
        }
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
