#include "Inventory/GHBagSlots.h"

int32 FGHBagLayout::FreeSlot() const
{
    using namespace GH::Pack;
    for (int32 I = 0; I < Cells && I < Slots.Num(); ++I)
        if (!Slots[I].Count) return I;
    return INDEX_NONE;
}

void FGHBagLayout::Initialize(const TArray<int32>& Totals)
{
    using namespace GH::Pack;
    Slots.Init(FGHBagSlot(),Total);
    int32 At = 6;
    for (int32 I = int32(EEntry::Dig); I <= int32(EEntry::Gun); ++I) Slots[At++] = FGHBagSlot(EEntry(I));
    Slots[At++] = FGHBagSlot(EEntry::Chest);
    At = 12;
    for (int32 I = int32(EEntry::Foundation); I <= int32(EEntry::Block); ++I) Slots[At++] = FGHBagSlot(EEntry(I));
    for (int32 I = Cells; I < Total; ++I)
        Slots[I] = FGHBagSlot(EEntry(int32(EEntry::Helmet) + I - Cells));
    Reconcile(Totals);
}

void FGHBagLayout::Reconcile(const TArray<int32>& Totals)
{
    using namespace GH::Pack;
    // 保留玩家拆分的位置。消耗从末堆扣，采集补到首堆。新材料无空位时仅合并一对同类堆。
    for (int32 Item = 0; Item < GH::Inventory::ResourceCount; ++Item)
    {
        int32 Left = Totals[Item], First = INDEX_NONE;
        for (int32 I = 0; I < Cells; ++I)
        {
            auto& Slot = Slots[I];
            if (Slot.Type != Item) continue;
            if (First == INDEX_NONE) First = I;
            Slot.Count = FMath::Min(Left,Slot.Count);
            Left -= Slot.Count;
            if (!Slot.Count) Slot = {};
        }
        if (!Left) continue;
        if (First == INDEX_NONE) First = FreeSlot();
        if (First == INDEX_NONE)
        {
            // 所有物品（不含重复堆）最多占满 30 格。
            for (int32 I = 0; I < Cells && First == INDEX_NONE; ++I)
                for (int32 J = I+1; J < Cells; ++J)
                    if (Slots[I].Type == Slots[J].Type)
                    {
                        Slots[I].Count += Slots[J].Count;
                        First = J;
                        break;
                    }
        }
        check(First != INDEX_NONE);
        auto& Target = Slots[First];
        Target = FGHBagSlot(EEntry(Item),Left + (Target.Type == Item ? Target.Count : 0));
    }
    ++Version;
}

bool FGHBagLayout::Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion)
{
    using namespace GH::Pack;
    if (Version != ExpectedVersion || Version == MAX_int32 || !Slots.IsValidIndex(From) ||
        !Slots.IsValidIndex(To) || From == To || Amount <= 0) return false;
    auto& A = Slots[From];
    auto& B = Slots[To];
    if (Amount > A.Count || (To >= Cells && WearSlot(A.Item()) != To) ||
        (From >= Cells && B.Count)) return false;
    if (B.Count && A.Type != B.Type)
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
    for (int32 I = 0; I < Cells; ++I)
    {
        const auto Slot = Slots[I];
        if (!Slot.Count) continue;
        auto* Match = Items.FindByPredicate([Slot](const FGHBagSlot& Other){ return Other.Type == Slot.Type; });
        if (Match) Match->Count += Slot.Count;
        else Items.Add(Slot);
    }
    Items.Sort([](const FGHBagSlot& A, const FGHBagSlot& B){ return A.Type < B.Type; });
    for (int32 I = 0; I < Cells; ++I) Slots[I] = Items.IsValidIndex(I) ? Items[I] : FGHBagSlot();
    ++Version;
    return true;
}

uint8 FGHBagLayout::Worn() const
{
    using namespace GH::Pack;
    uint8 Mask = 0;
    for (int32 I = Cells; I < Slots.Num(); ++I)
        if (Slots[I].Count) Mask |= 1 << (I - Cells);
    return Mask;
}
