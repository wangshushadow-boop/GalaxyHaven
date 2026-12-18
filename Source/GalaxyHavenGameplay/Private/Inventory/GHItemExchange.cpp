#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "EngineUtils.h"

AGHGroundItem* UGHInventoryComponent::NearestItem() const
{
    const auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!Pawn) return nullptr;
    double Best = 250.*250.;
    AGHGroundItem* Found = nullptr;
    for (auto* Item : TActorRange<AGHGroundItem>(GetWorld()))
    {
        const double D = FVector::DistSquared(Pawn->GetActorLocation(),Item->GetActorLocation());
        if (D > Best || !Item->Contents.Count || !Item->InReach(*Pawn)) continue;
        const auto& Slot = Item->Contents;
        if (Slot.Type < GH::Inventory::ResourceCount ?
            Snapshot.Quantity(Slot.Type) >= Snapshot.Limit(Slot.Type) :
            (Snapshot.Layout.Has(Slot.Item()) || Snapshot.Layout.FreeSlot() == INDEX_NONE)) continue;
        Found = Item;
        Best = D;
    }
    return Found;
}

void UGHInventoryComponent::ServerDrop_Implementation(int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard)
{
    using namespace GH::Pack;
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    auto& Layout = Snapshot.Layout;
    if (!Pawn || Layout.Version != LayoutVersion || Layout.Version == MAX_int32 || Snapshot.Revision == MAX_int32 ||
        !Layout.Slots.IsValidIndex(Index) || Index >= Cells || Count <= 0) return ClientDropResult(false);
    auto& Slot = Layout.Slots[Index];
    const auto Entry = Slot.Item();
    const bool bResource = Entry < EEntry::Foundation;
    if (!CanDrop(Entry) || Count > Slot.Count || (bDiscard && !bResource) ||
        (bResource && Count > Snapshot.Quantity(Slot.Type))) return ClientDropResult(false);
    // 工具留在手里时不可移出背包。先收起可以保证装备与丢下跨通道到达时不会复制工具。
    if (Entry >= EEntry::Dig && Entry <= EEntry::Gun && int32(Pawn->HeldItem()) == int32(Entry)-int32(EEntry::Dig)+1)
        return ClientDropResult(false);
    if (!bDiscard && !AGHGroundItem::Drop(*Pawn,FGHBagSlot(Entry,Count))) return ClientDropResult(false);
    if (bResource)
    {
        Snapshot.Bag[Slot.Type] -= Count;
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

void UGHInventoryComponent::ServerPickUp_Implementation(AGHGroundItem* Item)
{
    using namespace GH::Pack;
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!Pawn || !IsValid(Item) || Item->IsActorBeingDestroyed() || !Item->InReach(*Pawn)) return;
    auto& Stack = Item->Contents;
    auto& Layout = Snapshot.Layout;
    if (Stack.Count <= 0 || !CanDrop(Stack.Item()) || Layout.Version == MAX_int32) return;
    if (Stack.Type < GH::Inventory::ResourceCount)
    {
        const int32 Amount = FMath::Min(Stack.Count,Snapshot.Limit(Stack.Type)-Snapshot.Quantity(Stack.Type));
        if (Amount <= 0) return;
        GH::Inventory::FAmounts Delta{};
        Delta[Stack.Type] = Amount;
        FText Error;
        if (!ApplyMaterials(Delta,Snapshot.Revision,Error)) return;
        Stack.Count -= Amount;
    }
    else
    {
        const int32 Into = Layout.FreeSlot();
        if (Into == INDEX_NONE || Layout.Has(Stack.Item())) return;
        Layout.Slots[Into] = Stack;
        ++Layout.Version;
        Stack.Count = 0;
        GetOwner()->ForceNetUpdate();
    }
    Pawn->Hands().ShowGesture(EGHWorkGesture::Pickup);
    if (!Stack.Count) Item->Destroy();
    else Item->ForceNetUpdate();
}
