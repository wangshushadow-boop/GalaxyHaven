#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "EngineUtils.h"
#include <gametools/inventory/transfer.hpp>

int32 FGHInventorySnapshot::StockPickupQuantity(int32 Slot, int32 Count) const
{
    using namespace gametools::inventory;
    if (Revision <= 0 || Revision >= GH::Inventory::LastRegularVersion ||
        Stock.Num() != GH::Stock::SlotCount || !Stock.IsValidIndex(Slot)) return 0;
    return plan_transfer(Count,Stock[Slot],GH::Stock::Capacity,Count,TransferPolicy::AllowPartial).quantity;
}

namespace
{
    // 选择和执行使用同一份可收纳性判断。实际提交只消耗通过本轮试算的数量。
    struct FPickupPlan
    {
        int32 Count = 0;
        int32 Stock = INDEX_NONE;
        int32 Gear = INDEX_NONE;
        uint8 Material = GH::Inventory::ResourceCount;

        EGHResult Prepare(const AGHGroundItem& Item, const FGHInventorySnapshot& Bag)
        {
            using namespace GH::Pack;
            using namespace GH::Inventory;
            using namespace gametools::inventory;
            const auto& Stack = Item.Contents;
            if (Stack.Count <= 0) return EGHResult::Stale;
            if (Stack.Item() == EEntry::Stock)
            {
                if (Bag.Revision >= LastRegularVersion) return EGHResult::InventoryLimit;
                Stock = GH::Stock::Index(Item.StockMaterial, Item.StockShape);
                Count = Bag.StockPickupQuantity(Stock, Stack.Count);
            }
            else
            {
                if (!CanDrop(Stack.Item())) return EGHResult::Invalid;
                if (Bag.Layout.Version >= LastRegularVersion) return EGHResult::InventoryLimit;
                Material = MaterialIndex(Stack.Item());
                if (Material != ResourceCount)
                {
                    if (Bag.Revision >= LastRegularVersion) return EGHResult::InventoryLimit;
                    if (!Bag.CanReceiveMaterial(Material)) return EGHResult::NoRoom;
                    Count = plan_transfer(Stack.Count, Bag.Quantity(Material), Bag.Limit(Material),
                        Stack.Count, TransferPolicy::AllowPartial).quantity;
                }
                else
                {
                    if (Bag.Layout.Has(Stack.Item())) return EGHResult::Already;
                    Gear = Bag.Layout.FreeSlot();
                    if (Gear != INDEX_NONE) Count = Stack.Count;
                }
            }
            return Count > 0 ? EGHResult::Success : EGHResult::NoRoom;
        }

        GH::Inventory::EChange Apply(FGHInventorySnapshot& Bag, const FGHBagSlot& Stack) const
        {
            using namespace GH::Inventory;
            if (Stock != INDEX_NONE)
            {
                Bag.Stock[Stock] += Count;
                ++Bag.Revision;
            }
            else if (Gear != INDEX_NONE)
            {
                Bag.Layout.Slots[Gear] = Stack;
                ++Bag.Layout.Version;
            }
            else
            {
                FAmounts Delta{};
                Delta[Material] = Count;
                return Bag.PlanMaterials(Delta);
            }
            return EChange::Success;
        }
    };
}

GH::Interaction::FOption UGHInventoryComponent::PickupOption() const
{
    GH::Interaction::FOption Option(GH::Interaction::EVerb::PickUp);
    const auto* Pawn = OwnerCharacter();
    if (Pawn)
        for (auto* Item : TActorRange<AGHGroundItem>(GetWorld()))
            if (Item->Contents.Count > 0)
                Option.Consider(*Pawn, Item, {EGHParam::PickupReach}, [&]{ return FPickupPlan{}.Prepare(*Item, Snapshot); });
    return Option;
}

void UGHInventoryComponent::ServerDrop_Implementation(int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard)
{
    if (Snapshot.Revision) ClientDropResult(EGHDropSource::Bag, TryDrop(Index, Count, LayoutVersion, bDiscard));
}

bool UGHInventoryComponent::TryDrop(int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard)
{
    using namespace GH::Pack;
    auto* Pawn = OwnerCharacter();
    auto& Layout = Snapshot.Layout;
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Interact) ||
        Layout.Version != LayoutVersion || Layout.Version >= GH::Inventory::LastRegularVersion ||
        Snapshot.Revision <= 0 || Snapshot.Revision >= GH::Inventory::LastRegularVersion ||
        !Layout.IsBagSlot(Index) || Count <= 0) return false;
    const auto Slot = Layout.Slots[Index];
    const auto Entry = Slot.Item();
    const bool bResource = MaterialIndex(Entry) != GH::Inventory::ResourceCount;
    if (!CanDrop(Entry) || Count > Slot.Count || (bDiscard && !bResource) || !Layout.Materials()) return false;
    // 工具留在手里时不可移出背包。先收起可以保证装备与丢下跨通道到达时不会复制工具。
    if (Pawn->Hands().HeldEntry() == uint8(Entry))
        return false;
    AGHGroundItem* Item = nullptr;
    if (!bDiscard)
    {
        const int32 Revision = Snapshot.Revision;
        Item = AGHGroundItem::Drop(*Pawn,FGHBagSlot(Entry,Count,Slot.InstanceId));
        if (!Item) return false;
        if (Snapshot.Revision != Revision || Layout.Version != LayoutVersion)
        {
            Item->Destroy();
            return false;
        }
    }
    if (ChangeInventory([&]
    {
        auto& Selected = Layout.Slots[Index];
        Selected.Count -= Count;
        if (!Selected.Count) Selected = {};
        if (bResource) ++Snapshot.Revision;
        ++Layout.Version;
        return GH::Inventory::EChange::Success;
    }) != GH::Inventory::EChange::Success)
    {
        if (Item) Item->Destroy();
        return false;
    }
    GetOwner()->ForceNetUpdate();
    return true;
}

void UGHInventoryComponent::ServerDropStock_Implementation(uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision)
{
    if (Snapshot.Revision) ClientDropResult(EGHDropSource::Stock, TryDropStock(Material, Shape, Count, ExpectedRevision));
}

bool UGHInventoryComponent::TryDropStock(uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision)
{
    auto* Pawn = OwnerCharacter();
    const int32 Index = GH::Stock::Index(Material,Shape);
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Interact) || Snapshot.Revision != ExpectedRevision ||
        Index == INDEX_NONE || Count <= 0 || Count > GH::Stock::Capacity) return false;

    // 复用建造扣料事务。包裹有合法落点才提交，创建期间库存发生变化则撤回包裹。
    GH::Stock::FDelta Cost;
    Cost.Changes[Index] = -Count;
    FGHStockPayment Payment;
    if (PrepareConstruction(Cost,&Payment) != GH::Inventory::EChange::Success) return false;
    auto* Item = AGHGroundItem::Drop(*Pawn,FGHBagSlot(GH::Pack::EEntry::Stock,Count));
    if (!Item) return false;
    Item->StockMaterial = Material;
    Item->StockShape = Shape;
    if (!CommitConstruction(MoveTemp(Payment),ExpectedRevision))
    {
        Item->Destroy();
        return false;
    }
    return true;
}

void UGHInventoryComponent::ClientDropResult_Implementation(EGHDropSource Source, bool bSuccess)
{
    if (bSuccess) DropFailures.Remove(Source);
    else DropFailures.Add(Source);
}

EGHResult UGHInventoryComponent::PickUp(AGHGroundItem* Item)
{
    auto* Pawn = OwnerCharacter();
    if (!GetOwner()->HasAuthority() || !Pawn || !IsValid(Item)) return EGHResult::Stale;
    // 只复核请求指定的包裹。若它已被拿走，不能改捡附近的另一个包裹。
    FPickupPlan Plan;
    GH::Interaction::FOption Option(GH::Interaction::EVerb::PickUp);
    Option.Consider(*Pawn, Item, {EGHParam::PickupReach}, [&]{ return Plan.Prepare(*Item, Snapshot); });
    if (!Option.Available()) return Option.Status();
    auto& Stack = Item->Contents;
    const auto Changed = ChangeInventory([&]{ return Plan.Apply(Snapshot, Stack); });
    if (Changed != GH::Inventory::EChange::Success) return GH::Inventory::InventoryResult(Changed);
    Stack.Count -= Plan.Count;
    GetOwner()->ForceNetUpdate();
    if (!Stack.Count) Item->Destroy();
    else Item->ForceNetUpdate();
    return EGHResult::Success;
}
