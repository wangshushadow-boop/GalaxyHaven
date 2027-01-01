#include "Inventory/GHInventoryAuthority.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Planet/GHEquipment.h"
#include "Planet/GHPlanetCharacter.h"

void FGHInventoryAuthority::Drop(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, int32 Index, int32 Count,
    int32 LayoutVersion, bool bDiscard)
{
    if (Bag.GetSnapshot().Revision)
        Bag.ClientDropResult(Intent, EGHDropSource::Bag, Bag.TryDrop(Intent, Index, Count, LayoutVersion, bDiscard));
}

void FGHInventoryAuthority::DropStock(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, uint8 Material, EGHShape Shape,
    int32 Count, int32 ExpectedRevision)
{
    if (Bag.GetSnapshot().Revision)
        Bag.ClientDropResult(Intent, EGHDropSource::Stock, Bag.TryDropStock(Intent, Material, Shape, Count, ExpectedRevision));
}

void FGHInventoryAuthority::BuildChest(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, int32 ExpectedRevision, int32 ExpectedWoodCost)
{
    const auto Result = Bag.BuildChest(Intent, ExpectedRevision, ExpectedWoodCost);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven chest built=%d accessible=%d wood=%d"),
        Result == EGHResult::Success, Bag.ChestOption().Available(), Bag.GetSnapshot().Quantity(GH::Inventory::Wood));
    Bag.ClientChestResult(Intent, Result);
}

void FGHInventoryAuthority::Move(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, int32 From, int32 To, int32 Amount, int32 LayoutVersion)
{
    const bool bWear = GH::Pack::IsWearSlot(From) || GH::Pack::IsWearSlot(To);
    if (bWear)
    {
        const auto* Pawn = Bag.InteractionPawn(Intent, EGHHomeRight::Visit);
        if (!Pawn || !Pawn->Hands().CanChangeWearables())
            return Bag.ClientMoveRejected(Intent, EGHResult::Blocked);
    }
    const auto Result = GH::Inventory::InventoryResult(Bag.ChangeInventory([&]
    {
        if (bWear && !Intent.Resolve(Bag.GetOwner())) return GH::Inventory::EChange::Stale;
        return Bag.Snapshot.MoveSlot(From, To, Amount, LayoutVersion);
    }));
    if (Result == EGHResult::Success) Bag.PublishLayout();
    else Bag.ClientMoveRejected(bWear ? Intent : FGHActorIntent{}, Result);
}

void FGHInventoryAuthority::Sort(UGHInventoryComponent& Bag, int32 LayoutVersion)
{
    if (!Bag.Snapshot.Revision) return;
    const auto Result = GH::Inventory::InventoryResult(Bag.ChangeInventory([&] { return Bag.Snapshot.Layout.Sort(LayoutVersion); }));
    if (Result == EGHResult::Success) Bag.GetOwner()->ForceNetUpdate();
    else Bag.ClientMoveRejected({}, Result);
}

void FGHInventoryAuthority::Transfer(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, uint8 Item, bool bToChest,
    int32 Amount, int32 ExpectedRevision)
{
    using namespace GH::Inventory;
    const auto Reply = [&](EGHResult Result)
    {
        Bag.ClientTransferResult(Intent, Item, Result == EGHResult::Success ? Amount : 0, Bag.Snapshot.Revision, Result);
    };
    if (!Bag.Snapshot.Revision || !Intent.Resolve(Bag.GetOwner())) return Reply(EGHResult::Stale);
    if (const auto Status = Bag.ChestOption().Status(); Status != EGHResult::Success) return Reply(Status);
    const auto Totals = Bag.Snapshot.Layout.Materials();
    if (!Totals || !Bag.GetOwner()->HasAuthority() || Item >= MaterialCount() || !Bag.Snapshot.CanTransfer() ||
        Bag.Snapshot.Revision != ExpectedRevision || !Bag.CommitTransfer.IsBound() || Amount <= 0) return Reply(EGHResult::Stale);

    if (Amount != Bag.ChestMovePreview(Item, bToChest)) return Reply(EGHResult::Stale);
    const auto Result = Bag.CommitTransfer.Execute(Bag, [&](FGHInventorySnapshot& Next)
    {
        if (!Intent.Resolve(Bag.GetOwner())) return EGHResult::Stale;
        return InventoryResult(Bag.ApplyChestMove(Next, Item, bToChest, Amount, ExpectedRevision));
    });
    if (Result == EGHResult::Success && !GH::Players::CommitCharacter(Bag.GetOwner())) return;
    Reply(Result);
}
