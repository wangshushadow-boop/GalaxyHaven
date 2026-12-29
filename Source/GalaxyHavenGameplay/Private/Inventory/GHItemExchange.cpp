#include "Inventory/GHInventoryComponent.h"
#include "Debug/GHDebug.h"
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

AGHGroundItem* UGHInventoryComponent::NearestItem() const
{
    const auto* Pawn = OwnerCharacter();
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Pickup)) return nullptr;
    double Best = FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::PickupReach));
    AGHGroundItem* Found = nullptr;
    for (auto* Item : TActorRange<AGHGroundItem>(GetWorld()))
    {
        const double D = FVector::DistSquared(Pawn->GetActorLocation(),Item->GetActorLocation());
        if (D > Best || !Item->Contents.Count || !Item->InReach(*Pawn)) continue;
        const auto& Slot = Item->Contents;
        if (Slot.Item() == GH::Pack::EEntry::Stock)
        {
            const int32 Index = GH::Stock::Index(Item->StockMaterial,Item->StockShape);
            if (!Snapshot.StockPickupQuantity(Index,Slot.Count)) continue;
        }
        else
        {
            const auto Material = GH::Pack::MaterialIndex(Slot.Item());
            if (Material != GH::Inventory::ResourceCount ?
                !Snapshot.CanReceiveMaterial(Material) :
                (Snapshot.Layout.Has(Slot.Item()) || Snapshot.Layout.FreeSlot() == INDEX_NONE)) continue;
        }
        Found = Item;
        Best = D;
    }
    return Found;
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

bool UGHInventoryComponent::PickUp(AGHGroundItem* Item)
{
    using namespace GH::Pack;
    auto* Pawn = OwnerCharacter();
    if (!GetOwner()->HasAuthority() || !Pawn || !Pawn->Actions().Allows(EGHMotion::Pickup) || !IsValid(Item) ||
        Item->IsActorBeingDestroyed() || !Item->InReach(*Pawn)) return false;
    auto& Stack = Item->Contents;
    auto& Layout = Snapshot.Layout;
    if (Stack.Count <= 0) return false;
    const auto Material = MaterialIndex(Stack.Item());
    if (Stack.Item() == EEntry::Stock)
    {
        const int32 Index = GH::Stock::Index(Item->StockMaterial,Item->StockShape);
        const int32 Count = Snapshot.StockPickupQuantity(Index,Stack.Count);
        if (!Count) return false;
        if (ChangeInventory([&]
        {
            Snapshot.Stock[Index] += Count;
            ++Snapshot.Revision;
            return GH::Inventory::EChange::Success;
        }) != GH::Inventory::EChange::Success) return false;
        Stack.Count -= Count;
        GetOwner()->ForceNetUpdate();
    }
    else if (!CanDrop(Stack.Item()) || Layout.Version >= GH::Inventory::LastRegularVersion) return false;
    else if (Material != GH::Inventory::ResourceCount)
    {
        using namespace gametools::inventory;
        const auto Plan = plan_transfer(Stack.Count, Snapshot.Quantity(Material), Snapshot.Limit(Material),
            Stack.Count, TransferPolicy::AllowPartial);
        if (Plan.status != TransferStatus::Success || !ApplyMaterial(Material, Plan.quantity, Snapshot.Revision)) return false;
        Stack.Count -= Plan.quantity;
    }
    else
    {
        const int32 Into = Layout.FreeSlot();
        if (Into == INDEX_NONE || Layout.Has(Stack.Item())) return false;
        if (ChangeInventory([&]
        {
            Layout.Slots[Into] = Stack;
            ++Layout.Version;
            return GH::Inventory::EChange::Success;
        }) != GH::Inventory::EChange::Success) return false;
        Stack.Count = 0;
        GetOwner()->ForceNetUpdate();
    }
    if (!Stack.Count) Item->Destroy();
    else Item->ForceNetUpdate();
    return true;
}
