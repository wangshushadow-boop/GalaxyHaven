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
    // 两端按实际执行者查询，物资只在候选背包上试算。
    struct FPickupPlan
    {
        FGHInventorySnapshot Next;
        int32 Count = 0;

        EGHResult Add(const AGHGroundItem& Item)
        {
            using namespace GH::Pack;
            using namespace GH::Inventory;
            const auto& Stack = Item.Contents;
            if (Stack.Count <= 0) return EGHResult::Stale;
            if (Stack.Item() == EEntry::Stock)
            {
                if (Next.Revision >= LastRegularVersion) return EGHResult::InventoryLimit;
                const int32 Slot = GH::Stock::Index(Item.StockMaterial, Item.StockShape);
                Count = Next.StockPickupQuantity(Slot, Stack.Count);
                if (!Count) return EGHResult::NoRoom;
                Next.Stock[Slot] += Count;
                ++Next.Revision;
                return EGHResult::Success;
            }
            if (!CanDrop(Stack.Item())) return EGHResult::Invalid;
            if (Next.Layout.Version >= LastRegularVersion) return EGHResult::InventoryLimit;
            const auto Material = MaterialIndex(Stack.Item());
            if (Material != ResourceCount)
            {
                if (Next.Revision >= LastRegularVersion) return EGHResult::InventoryLimit;
                Count = Next.ReceiveAmount(Material, Stack.Count);
                if (!Count) return EGHResult::NoRoom;
                FAmounts Delta{};
                Delta[Material] = Count;
                return InventoryResult(Next.PlanMaterials(Delta));
            }
            if (Next.Layout.Has(Stack.Item())) return EGHResult::Already;
            const int32 Slot = Next.Layout.FreeSlot();
            if (Slot == INDEX_NONE) return EGHResult::NoRoom;
            Next.Layout.Slots[Slot] = Stack;
            ++Next.Layout.Version;
            Count = Stack.Count;
            return EGHResult::Success;
        }

        void Consider(GH::Interaction::FOption& Option, const AGHPlanetCharacter& Actor, AGHGroundItem& Item,
            const FGHInventorySnapshot& Bag, TFunctionRef<FGHInventoryReservation()> Pending)
        {
            Option.Consider(Actor, &Item, {EGHParam::PickupReach}, [&]
            {
                Next = Bag;
                const auto Status = Add(Item);
                return Status == EGHResult::Success ? GH::Inventory::InventoryResult(Pending().Check(Next)) : Status;
            });
        }
    };
}

GH::Interaction::FOption UGHInventoryComponent::PickupOption() const
{
    GH::Interaction::FOption Option(GH::Interaction::EVerb::PickUp);
    const auto* Pawn = InteractionPawn(FGHActorIntent::From(GetOwner()), EGHHomeRight::Visit);
    if (!Pawn) return Option;
    FPickupPlan Plan;
    for (auto* Item : TActorRange<AGHGroundItem>(GetWorld()))
        if (Item->Contents.Count > 0 && !Item->bPickingUp)
            Plan.Consider(Option, *Pawn, *Item, Snapshot, [this]{ return PendingGrants(); });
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

EGHResult UGHInventoryComponent::PickUp(AGHGroundItem* Item, int32 ExpectedCount, int32 DrawRequest)
{
    const auto Author = FGHActorAuthority::From(GetOwner());
    auto* Pawn = GH::Home::AuthorizedPlayer(Author, EGHHomeRight::Visit);
    // 同一包裹的数量只减不增。旧请求不能再次收取余量，也不能改捡别的包裹。
    if (!Snapshot.Revision || !Pawn || !Pawn->HasAuthority() || !Pawn->MatchesPickupDraw(DrawRequest) ||
        !IsValid(Item) || Item->bPickingUp || ExpectedCount <= 0 || Item->Contents.Count != ExpectedCount) return EGHResult::Stale;
    TGuardValue<bool> Claim(Item->bPickingUp, true);
    const int32 Revision = Snapshot.Revision, Layout = Snapshot.Layout.Version;
    const FVector From = Pawn->GetActorLocation(), To = Item->GetActorLocation();
    FPickupPlan Plan;
    GH::Interaction::FOption Option(GH::Interaction::EVerb::PickUp);
    Plan.Consider(Option, *Pawn, *Item, Snapshot, [this]{ return PendingGrants(); });
    if (!Option.Available()) return Option.Status();

    // 碰撞准备和预留回调都可能重入。只提交原角色、原目标和原库存的试算。
    if (GH::Home::AuthorizedPlayer(Author, EGHHomeRight::Visit) != Pawn || ForPlayer(*Pawn) != this ||
        Snapshot.Revision != Revision || Snapshot.Layout.Version != Layout || Item->Contents.Count != ExpectedCount ||
        Pawn->GetActorLocation() != From || Item->GetActorLocation() != To || !Pawn->Actions().Allows(EGHMotion::Pickup) ||
        !Pawn->MatchesPickupDraw(DrawRequest)) return EGHResult::Stale;
    if (!GH::Players::SaveCandidate(Author, Plan.Next)) return EGHResult::Blocked;

    Snapshot = MoveTemp(Plan.Next);
    Item->Contents.Count -= Plan.Count;
    GetOwner()->ForceNetUpdate();
    if (!Item->Contents.Count) Item->Destroy();
    else Item->ForceNetUpdate();
    return EGHResult::Success;
}
