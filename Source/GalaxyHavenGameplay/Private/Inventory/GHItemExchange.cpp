#include "Inventory/GHInventoryComponent.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "EngineUtils.h"
#include <gametools/inventory/transfer.hpp>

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
        const auto Material = GH::Pack::MaterialIndex(Slot.Item());
        if (Material != GH::Inventory::ResourceCount ?
            !Snapshot.CanReceiveMaterial(Material) :
            (Snapshot.Layout.Has(Slot.Item()) || Snapshot.Layout.FreeSlot() == INDEX_NONE)) continue;
        Found = Item;
        Best = D;
    }
    return Found;
}

void UGHInventoryComponent::ServerDrop_Implementation(int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard)
{
    using namespace GH::Pack;
    auto* Pawn = OwnerCharacter();
    auto& Layout = Snapshot.Layout;
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Interact) ||
        Layout.Version != LayoutVersion || Layout.Version >= GH::Inventory::LastRegularVersion ||
        Snapshot.Revision >= GH::Inventory::LastRegularVersion ||
        !Layout.IsBagSlot(Index) || Count <= 0) return ClientDropResult(false);
    auto& Slot = Layout.Slots[Index];
    const auto Entry = Slot.Item();
    const auto Material = MaterialIndex(Entry);
    const bool bResource = Material != GH::Inventory::ResourceCount;
    if (!CanDrop(Entry) || Count > Slot.Count || (bDiscard && !bResource) ||
        (bResource && Count > Snapshot.Quantity(Material))) return ClientDropResult(false);
    // 工具留在手里时不可移出背包。先收起可以保证装备与丢下跨通道到达时不会复制工具。
    if (Pawn->Hands().HeldEntry() == uint8(Entry))
        return ClientDropResult(false);
    if (!bDiscard && !AGHGroundItem::Drop(*Pawn,FGHBagSlot(Entry,Count,Slot.InstanceId))) return ClientDropResult(false);
    if (bResource)
    {
        Snapshot.Bag[Material] -= Count;
        ++Snapshot.Revision;
    }
    Slot.Count -= Count;
    if (!Slot.Count) Slot = {};
    ++Layout.Version;
    GetOwner()->ForceNetUpdate();
    ClientDropResult(true);
}

void UGHInventoryComponent::ClientDropResult_Implementation(bool bSuccess)
{
    DropFeedback = bSuccess ? FText::GetEmpty() : INVTEXT("物品或位置已变化，操作未完成");
}

bool UGHInventoryComponent::PickUp(AGHGroundItem* Item)
{
    using namespace GH::Pack;
    auto* Pawn = OwnerCharacter();
    if (!GetOwner()->HasAuthority() || !Pawn || !Pawn->Actions().Allows(EGHMotion::Pickup) || !IsValid(Item) ||
        Item->IsActorBeingDestroyed() || !Item->InReach(*Pawn)) return false;
    auto& Stack = Item->Contents;
    auto& Layout = Snapshot.Layout;
    if (Stack.Count <= 0 || !CanDrop(Stack.Item()) || Layout.Version >= GH::Inventory::LastRegularVersion) return false;
    const auto Material = MaterialIndex(Stack.Item());
    if (Material != GH::Inventory::ResourceCount)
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
        Layout.Slots[Into] = Stack;
        ++Layout.Version;
        Stack.Count = 0;
        GetOwner()->ForceNetUpdate();
    }
    if (!Stack.Count) Item->Destroy();
    else Item->ForceNetUpdate();
    return true;
}
