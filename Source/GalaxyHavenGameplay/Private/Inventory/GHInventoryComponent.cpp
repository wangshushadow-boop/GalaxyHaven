#include "Inventory/GHInventoryComponent.h"
#include "Inventory/WoodTransfer.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

UGHInventoryComponent::UGHInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHInventoryComponent::BeginPlay()
{
    Super::BeginPlay();
    if (GetOwner()->HasAuthority() && Snapshot.Revision == 0)
    {
        Snapshot.Bag = GH::Inventory::InitialBag;
        Snapshot.Chest = GH::Inventory::InitialChest;
        Snapshot.Revision = 1;
    }
}

void UGHInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Snapshot, COND_OwnerOnly);
}

int32 UGHInventoryComponent::GetCapacity() const
{
    return GH::Inventory::Capacity;
}

int32 UGHInventoryComponent::GetBatchSize() const
{
    return GH::Inventory::BatchSize;
}

int32 UGHInventoryComponent::PreviewTransfer(bool bToChest) const
{
    const int32 Source = bToChest ? Snapshot.Bag : Snapshot.Chest;
    const int32 Target = bToChest ? Snapshot.Chest : Snapshot.Bag;
    return GH::Inventory::Preview(Source, Target, GetBatchSize());
}

void UGHInventoryComponent::RequestTransfer(bool bToChest)
{
    const APlayerController* Player = Cast<APlayerController>(GetOwner());
    if (!Player || !Player->IsLocalController() || IsPending() || PreviewTransfer(bToChest) == 0)
    {
        return;
    }
    bPending = true;
    ServerTransfer(bToChest, GetBatchSize(), Snapshot.Revision);
}

void UGHInventoryComponent::ServerTransfer_Implementation(bool bToChest, int32 Requested, int32 ExpectedRevision)
{
    // RPC 只能由该控制器的所属连接发起。数量和版本仍需按服务端库存复核。
    int32& Source = bToChest ? Snapshot.Bag : Snapshot.Chest;
    int32& Target = bToChest ? Snapshot.Chest : Snapshot.Bag;
    const int32 Moved = GH::Inventory::TryMove(Source, Target, Snapshot.Revision, ExpectedRevision, Requested);
    if (Moved > 0)
    {
        GetOwner()->ForceNetUpdate();
    }
    ClientTransferResult(Moved, Snapshot.Revision);
}

void UGHInventoryComponent::ClientTransferResult_Implementation(int32 Moved, int32 ServerRevision)
{
    // 确认消息可能先于属性复制到达。等待对应快照后才允许下一次操作。
    LastMoved = Moved;
    ConfirmedRevision = ServerRevision;
    bPending = false;
}
