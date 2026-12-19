#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHHandSlots.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "EngineUtils.h"

AGHGroundItem* UGHInventoryComponent::NearestItem() const
{
    const auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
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
            Snapshot.Quantity(Material) >= Snapshot.Limit(Material) :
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
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Interact) ||
        Layout.Version != LayoutVersion || Layout.Version == MAX_int32 || Snapshot.Revision == MAX_int32 ||
        !Layout.IsBagSlot(Index) || Count <= 0) return ClientDropResult(false);
    auto& Slot = Layout.Slots[Index];
    const auto Entry = Slot.Item();
    const auto Material = MaterialIndex(Entry);
    const bool bResource = Material != GH::Inventory::ResourceCount;
    if (!CanDrop(Entry) || Count > Slot.Count || (bDiscard && !bResource) ||
        (bResource && Count > Snapshot.Quantity(Material))) return ClientDropResult(false);
    // 工具留在手里时不可移出背包。先收起可以保证装备与丢下跨通道到达时不会复制工具。
    if (IsHandItem(Entry) && HandEntry(Pawn->HeldItem()) == Entry)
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

void UGHInventoryComponent::ServerPickUp_Implementation(AGHGroundItem* Item, int32 DrawRequest)
{
    using namespace GH::Pack;
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Pickup) || !IsValid(Item) ||
        Item->IsActorBeingDestroyed() || !Item->InReach(*Pawn)) return;
    // 控制器和角色走不同通道，旧拾取不能取消下一次开弓。
    if (Pawn->Hands().DrawingBow() && Pawn->Hands().BowRequest()!=DrawRequest) return;
    auto& Stack = Item->Contents;
    auto& Layout = Snapshot.Layout;
    if (Stack.Count <= 0 || !CanDrop(Stack.Item()) || Layout.Version == MAX_int32) return;
    const auto Material = MaterialIndex(Stack.Item());
    if (Material != GH::Inventory::ResourceCount)
    {
        const int32 Amount = FMath::Min(Stack.Count,Snapshot.Limit(Material)-Snapshot.Quantity(Material));
        if (Amount <= 0) return;
        GH::Inventory::FAmounts Delta{};
        Delta[Material] = Amount;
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
    Pawn->Hands().CancelBow();
    Pawn->Hands().ShowGesture(EGHWorkGesture::Pickup);
    if (!Stack.Count) Item->Destroy();
    else Item->ForceNetUpdate();
}
