#include "UI/Inventory/GHFieldPack.h"
#include "Inventory/GHItemCatalog.h"
#include "Framework/Application/SlateApplication.h"

namespace GH::Pack
{
    EPage Category(EEntry Item)
    {
        if (MaterialIndex(Item) != Inventory::ResourceCount) return EPage::Materials;
        if (WearSlot(Item) != INDEX_NONE) return EPage::Equipment;
        switch (HandItem(Item))
        {
        case EGHHeldItem::Sword:
        case EGHHeldItem::Bow:
        case EGHHeldItem::Firearm: return EPage::Equipment;
        case EGHHeldItem::Empty: break;
        default: return EPage::Tools;
        }
        if ((Item >= EEntry::Blast && Item <= EEntry::Winch) || Item == EEntry::Chest)
            return EPage::Tools;
        return EPage::All;
    }

    void FCategoryLayout::Refresh(EPage Page, const FGHBagLayout& Bag)
    {
        const int32 Capacity = Bag.Capacity();
        if (Version == Bag.Version && Positions.Num() == Capacity) return;
        TArray<FPageSlot> Next, Added;
        Next.SetNum(Capacity);
        // 先恢复仍然存在的物品，再给新增物品或扩容失效的物品找空格。不压缩中间的空位。
        for (int32 I = 0; I < Capacity; ++I)
        {
            const int32 Index = BagSlot(I);
            const auto& Cell = Bag.Slots[Index];
            if (!Cell.Count || Category(Cell.Item()) != Page) continue;
            const FPageSlot Entry{Cell.Item(),Cell.InstanceId,Index};
            const int32 Pos = Positions.IndexOfByPredicate([&](const FPageSlot& Old) {
                return Old.Item == Entry.Item && Old.Instance == Entry.Instance;
            });
            if (Next.IsValidIndex(Pos) && Next[Pos].Index == INDEX_NONE) Next[Pos] = Entry;
            else Added.Add(Entry);
        }
        int32 NewItem = 0;
        for (auto& Position : Next)
        {
            if (NewItem == Added.Num()) break;
            if (Position.Index == INDEX_NONE) Position = Added[NewItem++];
        }
        Positions = MoveTemp(Next);
        Version = Bag.Version;
    }

    bool FCategoryLayout::Relocate(int32 From, int32 To, int32 Blank)
    {
        const auto Find = [this](int32 Index) {
            return Positions.IndexOfByPredicate([Index](const FPageSlot& Slot) { return Slot.Index == Index; });
        };
        const int32 Start = Find(From);
        const int32 End = To == INDEX_NONE ? Blank : Find(To);
        if (From == INDEX_NONE || !Positions.IsValidIndex(Start) || !Positions.IsValidIndex(End) || Positions[End].Index != To)
            return false;
        Positions.Swap(Start,End);
        return true;
    }

    void FCategoryLayout::Sort()
    {
        Positions.StableSort([](const FPageSlot& A, const FPageSlot& B) {
            if (A.Index == INDEX_NONE || B.Index == INDEX_NONE) return B.Index == INDEX_NONE && A.Index != INDEX_NONE;
            return A.Item < B.Item;
        });
    }

    void FPackMemory::Select(EPage Page, const FGHBagLayout& Layout, int32 Slot, EEntry Template)
    {
        Tab = Page;
        Index = Slot;
        const auto& Slots = Layout.Slots;
        Item = Slots.IsValidIndex(Index) ? Slots[Index].Item() : Template;
        Instance = Slots.IsValidIndex(Index) ? Slots[Index].InstanceId : 0;
    }

    int32 FPackMemory::Restore(const FGHBagLayout& Layout)
    {
        // 整理或穿戴会改变格号。装备按实例找回，材料优先保留原堆，再找同类剩余堆。
        if (Index == INDEX_NONE) return Index;
        const auto Same = [this](const FGHBagSlot& Cell)
        {
            return Cell.Count > 0 && Cell.Item() == Item && Cell.InstanceId == Instance;
        };
        if (!Layout.Slots.IsValidIndex(Index) || !Same(Layout.Slots[Index]))
            Select(Tab, Layout, Layout.Slots.IndexOfByPredicate(Same), EEntry::Empty);
        return Index;
    }

    FSlotMove::EResult FSlotMove::Prepare(const FGHBagLayout& Layout, EPage Tab, FPackMemory& Memory)
    {
        if (Version == INDEX_NONE || LayoutVersion(Layout) != Version || !Layout.Slots.IsValidIndex(From) ||
            (!Layout.IsBagSlot(From) && !IsWearSlot(From)) || Count <= 0 || Count > Layout.Slots[From].Count)
        {
            Message = INVTEXT("格位已变化，请重新选择物品");
            return EResult::Rejected;
        }
        const auto& A = Layout.Slots[From];
        const bool bCategory = Tab != EPage::All && Tab < EPage::Chest;
        if (Blank != INDEX_NONE && !bCategory) return EResult::Rejected;
        if (bCategory && (Blank != INDEX_NONE || Layout.IsBagSlot(To)))
        {
            auto& Page = Memory.Pages[int32(Tab)];
            if (Page.Version != Version || (Blank != INDEX_NONE &&
                (!Page.Positions.IsValidIndex(Blank) || Page.Positions[Blank].Index != INDEX_NONE))) return EResult::Rejected;

            // 整堆在分类内自由换位，不交换其他页的物品。同种材料叠放仍需服务端合并。
            if (!IsWearSlot(From) && Count == A.Count &&
                (Blank != INDEX_NONE || (Layout.Slots[To].Count && Layout.Slots[To].Type != A.Type)))
            {
                return Page.Relocate(From,To,Blank) ? EResult::Reordered : EResult::Rejected;
            }
            if (Blank != INDEX_NONE)
            {
                if (Category(A.Item()) != Tab)
                {
                    Message = INVTEXT("请在全部或装备页卸下装备");
                    return EResult::Rejected;
                }
                // 拆堆或卸装会新增背包占用。只向服务端请求真实空位，绝不覆盖其他分类。
                To = Layout.FreeSlot();
            }
        }
        if (!Layout.IsBagSlot(To) && !IsWearSlot(To))
        {
            Message = To == INDEX_NONE ? INVTEXT("背包已满，请先整理或存放物品，留出空位") : INVTEXT("目标格位未开放");
            return EResult::Rejected;
        }
        const auto& B = Layout.Slots[To];
        if ((IsWearSlot(To) && WearSlot(A.Item()) != To) || (IsWearSlot(From) && B.Count))
        {
            Message = INVTEXT("请放到空格或对应装备位");
            return EResult::Rejected;
        }
        if (Count < A.Count && B.Count && A.Type != B.Type)
        {
            Message = INVTEXT("请选择空格或同类材料");
            return EResult::Rejected;
        }
        if (Blank != INDEX_NONE || IsWearSlot(From) || IsWearSlot(To))
        {
            auto Preview = Layout;
            const auto Result = Preview.Move(From,To,Count,Version);
            if (Result != Inventory::EChange::Success)
            {
                Message = Result == Inventory::EChange::NoSlot ? INVTEXT("换装后容量不足，请先整理背包或将材料存入箱子") :
                    INVTEXT("目标位置不可用或背包无法变更");
                return EResult::Rejected;
            }
            if (Blank != INDEX_NONE)
            {
                // 只预留显示位置，收到带相同实例号的库存快照后才绘制新物品。
                const uint64 Instance = IsWearSlot(From) ? A.InstanceId : Preview.Slots[To].InstanceId;
                Memory.Pages[int32(Tab)].Positions[Blank] = {A.Item(),Instance,INDEX_NONE};
            }
        }
        return EResult::Submit;
    }

    bool Dragged(FVector2D Start, FVector2D Point)
    {
        return (Point - Start).SizeSquared() >= FSlateApplication::Get().GetDragTriggerDistanceSquared();
    }

    void FBagDrag::Begin(int32 Index, const FGHBagSlot& Slot, FVector2D Point, bool bHalf, bool bSingle)
    {
        *this = {};
        Source = Index;
        Item = Slot.Item();
        Start = Pointer = Point;
        bPartial = Slot.Count > 1 && (bHalf || bSingle);
        Amount = bPartial ? Slot.SelectQuantity(bSingle ? 1 : Slot.Count / 2, 1) : Slot.Count;
    }

    void FBagDrag::Carry(int32 Index, EEntry Entry, int32 Count, FVector2D Point)
    {
        *this = {};
        Source = Index;
        Item = Entry;
        Start = Pointer = Point;
        Amount = Count;
        bPartial = bCarrying = true;
    }

    void FBagDrag::Move(FVector2D Point, int32 Target, bool bOutside, bool bOverBar)
    {
        Pointer = Point;
        // 背包隐藏后继续拖到场景，进入快捷栏则结束地表预览。拆出的材料只允许放回格位。
        bPulling = !bOverBar && (bPulling || (bOutside && !bPartial && Draggable(Item) && Moved()));
        Hover = bOverBar || bPulling ? INDEX_NONE : Target;
    }

    bool FBagDrag::SetAmount(int64 Requested, const FGHBagLayout& Layout)
    {
        if (!bPartial || !Layout.Slots.IsValidIndex(Source)) return false;
        const int32 Quantity = Layout.Slots[Source].SelectQuantity(Requested, 1);
        if (!Quantity) return false;
        Amount = Quantity;
        return true;
    }

    bool FBagDrag::CanBind(EEntry Entry, const FGHBagLayout& Layout) const
    {
        return Pressed() && !bPartial && Item == Entry &&
            Layout.IsBagSlot(Source) && Layout.Slots[Source].Count > 0 && Layout.Slots[Source].Item() == Item;
    }
}
