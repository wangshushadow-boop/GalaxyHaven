#include "Inventory/GHInventoryComponent.h"
#include "Inventory/WoodTransfer.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include <gametools/inventory/batch.hpp>

using namespace GH::Inventory;

UGHInventoryComponent::UGHInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHInventoryComponent::BeginPlay()
{
    Super::BeginPlay();
    if (GetOwner()->HasAuthority() && Snapshot.Revision == 0)
    {
        Snapshot.Bag.Init(0, ResourceCount);
        Snapshot.Chest.Init(0, ResourceCount);
        Snapshot.Bag[Wood] = InitialBag;
#if WITH_DEV_AUTOMATION_TESTS
        if (FParse::Param(FCommandLine::Get(),TEXT("GHBlockTestStone"))) Snapshot.Bag[Stone] = 2;
#endif
        Snapshot.Chest[Wood] = InitialChest;
        Snapshot.Revision = 1;
    }
}

void UGHInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Snapshot, COND_OwnerOnly);
}

int32 UGHInventoryComponent::PreviewTransfer(uint8 Item, bool bToChest) const
{
    if (Item >= ResourceCount || !Snapshot.Revision) return 0;
    const auto& Def = Resources[Item];
    return Preview(Snapshot.Quantity(Item, bToChest), Snapshot.Quantity(Item, !bToChest),
        Def.TransferLimit, Def.Capacity, Def.TransferLimit);
}

void UGHInventoryComponent::RequestTransfer(uint8 Item, bool bToChest)
{
    const auto* Player = Cast<APlayerController>(GetOwner());
    if (!Player || !Player->IsLocalController() || IsPending() || !PreviewTransfer(Item, bToChest)) return;
    bPending = true;
    ServerTransfer(Item, bToChest, Snapshot.Revision);
}

void UGHInventoryComponent::ServerTransfer_Implementation(uint8 Item, bool bToChest, int32 ExpectedRevision)
{
    int32 Moved = 0;
    if (Item < ResourceCount && Snapshot.Revision > 0)
    {
        auto& Source = bToChest ? Snapshot.Bag : Snapshot.Chest;
        auto& Target = bToChest ? Snapshot.Chest : Snapshot.Bag;
        const auto& Def = Resources[Item];
        Moved = TryMove(Source[Item], Target[Item], Snapshot.Revision, ExpectedRevision,
            Def.TransferLimit, Def.Capacity, Def.TransferLimit);
        if (Moved) GetOwner()->ForceNetUpdate();
    }
    ClientTransferResult(Item, Moved, Snapshot.Revision);
}

void UGHInventoryComponent::ClientTransferResult_Implementation(uint8 Item, int32 Moved, int32 ServerRevision)
{
    TransferFeedback = Moved && Item < ResourceCount ?
        FText::FromString(FString::Printf(TEXT("已转移 %d 份%s"), Moved, Resources[Item].Name)) :
        NSLOCTEXT("GHInventory", "Stale", "库存已变化，请重试");
    ConfirmedRevision = ServerRevision;
    bPending = false;
}

bool UGHInventoryComponent::ApplyMaterials(const FAmounts& Amounts, int32 ExpectedRevision, FText& Error)
{
    if (!GetOwner()->HasAuthority() || ExpectedRevision <= 0 || Snapshot.Revision != ExpectedRevision ||
        Snapshot.Revision == MAX_int32)
    {
        Error = NSLOCTEXT("GHInventory", "Changed", "库存已变化，请重新瞄准施工");
        return false;
    }
    FAmounts Limits;
    for (int32 I = 0; I < ResourceCount; ++I) Limits[I] = Resources[I].Capacity;
    using namespace gametools::inventory;
    const auto Result = apply_batch({Snapshot.Bag.GetData(), size_t(Snapshot.Bag.Num())}, Amounts, Limits);
    if (Result != BatchStatus::Success)
    {
        Error = Result == BatchStatus::InsufficientSource ?
            NSLOCTEXT("GHInventory", "Short", "泥土和石材不足，请先挖掘或从箱子取出") :
            NSLOCTEXT("GHInventory", "Full", "背包容量不足，请按 I 存入私人箱子");
        return false;
    }
    ++Snapshot.Revision;
    GetOwner()->ForceNetUpdate();
    return true;
}
