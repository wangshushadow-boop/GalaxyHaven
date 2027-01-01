#include "Inventory/GHInventoryPlacement.h"
#include "Home/GHHome.h"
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
                    Count = Bag.ReceiveAmount(Material, Stack.Count);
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

        // 可达性取决于实际角色，容量和预留取决于获准使用的资产。
        void Consider(GH::Interaction::FOption& Option, const AGHPlanetCharacter& Actor, AGHGroundItem& Item,
            const FGHInventorySnapshot& Bag, const FGHInventoryReservation* Preview = nullptr)
        {
            Option.Consider(Actor, &Item, {EGHParam::PickupReach}, [&]
            {
                using namespace GH::Inventory;
                const auto Status = Prepare(Item, Bag);
                if (Status != EGHResult::Success || !Preview || !Preview->NeedsCheckAfterWrite(Bag)) return Status;
                auto Next = Bag;
                const auto Result = Apply(Next, Item.Contents);
                return InventoryResult(Result == EChange::Success ? Preview->Check(Next) : Result);
            });
        }
    };
}

GH::Interaction::FOption UGHInventoryComponent::PickupOption() const
{
    GH::Interaction::FOption Option(GH::Interaction::EVerb::PickUp);
    const auto* Pawn = InteractionPawn(FGHActorIntent::From(GetOwner()), EGHHomeRight::Visit);
    if (!Pawn) return Option;
    const auto Pending = PendingGrants();
    for (auto* Item : TActorRange<AGHGroundItem>(GetWorld()))
        if (Item->Contents.Count > 0) FPickupPlan{}.Consider(Option, *Pawn, *Item, Snapshot, &Pending);
    return Option;
}

// 延迟生成期间可能换手。建材独立扣账，背包物品在提交前仍要复核手持状态。
static bool PlaceParcel(FGHInventoryPlacement& Plan, AGHPlanetCharacter& Pawn, const FGHBagSlot& Parcel,
    uint8 Material = 0, EGHShape Shape = EGHShape::None)
{
    const auto Site = AGHGroundItem::FindSite(Pawn);
    return Site && Plan.Commit<AGHGroundItem>(Pawn, *Site, EGHHomeRight::Visit,
        [&]{ return Parcel.Item() == GH::Pack::EEntry::Stock || Pawn.Hands().HeldEntry() != Parcel.Type; },
        [&](AGHGroundItem& Item)
        {
            Item.Contents = Parcel;
            Item.StockMaterial = Material;
            Item.StockShape = Shape;
        }) == EGHResult::Success;
}

void UGHInventoryComponent::ServerDrop_Implementation(const FGHActorIntent& Intent, int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard)
{
    if (Snapshot.Revision) ClientDropResult(Intent, EGHDropSource::Bag, TryDrop(Intent, Index, Count, LayoutVersion, bDiscard));
}

bool UGHInventoryComponent::TryDrop(const FGHActorIntent& Intent, int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard)
{
    using namespace GH::Pack;
    auto* Pawn = InteractionPawn(Intent, EGHHomeRight::Visit);
    auto& Layout = Snapshot.Layout;
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Interact) ||
        Layout.Version != LayoutVersion || Layout.Version >= GH::Inventory::LastRegularVersion ||
        Snapshot.Revision <= 0 || Snapshot.Revision >= GH::Inventory::LastRegularVersion ||
        Count <= 0 || !Layout.CanDropSlot(Index, EEntry(Pawn->Hands().HeldEntry()), bDiscard) ||
        Count > Layout.Slots[Index].Count || !Layout.Materials()) return false;
    const auto Entry = Layout.Slots[Index].Item();
    const bool bResource = MaterialIndex(Entry) != GH::Inventory::ResourceCount;
    using GH::Inventory::EChange;
    const auto Take = [&](FGHInventorySnapshot& Stock, FGHBagSlot* Parcel)
    {
        const auto Result = Stock.Layout.MoveStack(Index, Parcel, Count);
        if (bResource && Result == EChange::Success) ++Stock.Revision;
        return Result;
    };
    const FGHActorAuthority Author(*Pawn);
    if (bDiscard)
    {
        if (ChangeInventory([&]
        {
            return GH::Home::AuthorizedPlayer(Author, EGHHomeRight::Visit) && Pawn->Actions().Allows(EGHMotion::Interact) &&
                Layout.CanDropSlot(Index, EEntry(Pawn->Hands().HeldEntry()), true) ? Take(Snapshot, nullptr) : EChange::Stale;
        }) != EChange::Success || !GH::Players::CommitCharacter(Author)) return false;
        GetOwner()->ForceNetUpdate();
        return true;
    }

    FGHInventoryPlacement Plan(*this, Author);
    FGHBagSlot Parcel;
    return Take(Plan.Next, &Parcel) == EChange::Success && PlaceParcel(Plan, *Pawn, Parcel);
}

void UGHInventoryComponent::ServerDropStock_Implementation(const FGHActorIntent& Intent, uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision)
{
    if (Snapshot.Revision) ClientDropResult(Intent, EGHDropSource::Stock, TryDropStock(Intent, Material, Shape, Count, ExpectedRevision));
}

bool UGHInventoryComponent::TryDropStock(const FGHActorIntent& Intent, uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision)
{
    auto* Pawn = InteractionPawn(Intent, EGHHomeRight::Visit);
    const int32 Index = GH::Stock::Index(Material,Shape);
    if (!Pawn || !Pawn->Actions().Allows(EGHMotion::Interact) || Snapshot.Revision != ExpectedRevision ||
        Index == INDEX_NONE || Count <= 0 || Count > GH::Stock::Capacity) return false;

    FGHInventoryPlacement Plan(*this, FGHActorAuthority(*Pawn));
    GH::Stock::FDelta Cost;
    Cost.Changes[Index] = -Count;
    FGHStockPayment Payment;
    if (Payment.Prepare(Plan.Next, Cost) != GH::Inventory::EChange::Success || !Payment.Apply(Plan.Next)) return false;
    return PlaceParcel(Plan, *Pawn, FGHBagSlot(GH::Pack::EEntry::Stock, Count), Material, Shape);
}

void UGHInventoryComponent::ClientDropResult_Implementation(const FGHActorIntent& Intent, EGHDropSource Source, bool bSuccess)
{
    if (!Intent.Resolve(GetOwner())) return;
    if (bSuccess) DropFailures.Remove(Source);
    else DropFailures.Add(Source, Intent);
}

EGHResult UGHInventoryComponent::PickUp(AGHGroundItem* Item)
{
    const auto Author = FGHActorAuthority::From(GetOwner());
    auto* Pawn = GH::Home::AuthorizedPlayer(Author, EGHHomeRight::Visit);
    if (!Snapshot.Revision || !GetOwner()->HasAuthority() || !Pawn || !IsValid(Item)) return EGHResult::Stale;
    // 只复核请求指定的包裹。若它已被拿走，不能改捡附近的另一个包裹。
    FPickupPlan Plan;
    GH::Interaction::FOption Option(GH::Interaction::EVerb::PickUp);
    Plan.Consider(Option, *Pawn, *Item, Snapshot);
    if (!Option.Available()) return Option.Status();
    const auto Changed = ChangeInventory([&]
    {
        if (!GH::Home::AuthorizedPlayer(Author, EGHHomeRight::Visit) || !IsValid(Item)) return GH::Inventory::EChange::Stale;
        return Plan.Apply(Snapshot, Item->Contents);
    });
    if (Changed != GH::Inventory::EChange::Success) return GH::Inventory::InventoryResult(Changed);
    if (!GH::Players::CommitCharacter(Author)) return EGHResult::Blocked;
    auto& Stack = Item->Contents;
    Stack.Count -= Plan.Count;
    GetOwner()->ForceNetUpdate();
    if (!Stack.Count) Item->Destroy();
    else Item->ForceNetUpdate();
    return EGHResult::Success;
}
