#include "Inventory/GHInventoryPlacement.h"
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
    if (!Pawn) return Option;
    const auto Pending = PendingGrants();
    for (auto* Item : TActorRange<AGHGroundItem>(GetWorld()))
    {
        if (Item->Contents.Count <= 0) continue;
        Option.Consider(*Pawn, Item, {EGHParam::PickupReach}, [&]
        {
            using namespace GH::Inventory;
            FPickupPlan Plan;
            const auto Status = Plan.Prepare(*Item, Snapshot);
            if (Status != EGHResult::Success || !Pending.NeedsCheckAfterWrite(Snapshot)) return Status;
            auto Next = Snapshot;
            const auto Result = Plan.Apply(Next, Item->Contents);
            return InventoryResult(Result == EChange::Success ? Pending.Check(Next) : Result);
        });
    }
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
    using GH::Inventory::EChange;
    const auto Take = [&](FGHInventorySnapshot& Stock, FGHBagSlot* Parcel)
    {
        const auto Result = Stock.Layout.MoveStack(Index, Parcel, Count);
        if (bResource && Result == EChange::Success) ++Stock.Revision;
        return Result;
    };
    if (bDiscard)
    {
        if (ChangeInventory([&]{ return Take(Snapshot, nullptr); }) != EChange::Success) return false;
        GetOwner()->ForceNetUpdate();
        return true;
    }

    FGHInventoryPlacement Plan(*this);
    FGHBagSlot Parcel;
    if (Take(Plan.Next, &Parcel) != EChange::Success) return false;
    const auto Site = AGHGroundItem::FindSite(*Pawn);
    return Site && Plan.Commit<AGHGroundItem>(*Pawn, *Site,
        [&]{ return Pawn->Hands().HeldEntry() != uint8(Entry); },
        [&](AGHGroundItem& Item){ Item.Contents = Parcel; }) == EGHResult::Success;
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

    FGHInventoryPlacement Plan(*this);
    GH::Stock::FDelta Cost;
    Cost.Changes[Index] = -Count;
    FGHStockPayment Payment;
    if (Payment.Prepare(Plan.Next, Cost) != GH::Inventory::EChange::Success || !Payment.Apply(Plan.Next)) return false;
    const auto Site = AGHGroundItem::FindSite(*Pawn);
    return Site && Plan.Commit<AGHGroundItem>(*Pawn, *Site, []{ return true; }, [&](AGHGroundItem& Item)
    {
        Item.Contents = FGHBagSlot(GH::Pack::EEntry::Stock, Count);
        Item.StockMaterial = Material;
        Item.StockShape = Shape;
    }) == EGHResult::Success;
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
