#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/GHMaterials.h"
#include "GHInventoryComponent.generated.h"

USTRUCT()
struct FGHInventorySnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<int32> Bag;

    UPROPERTY()
    TArray<int32> Chest;

    UPROPERTY()
    int32 Revision = 0;

    int32 Quantity(int32 Item, bool bBag = true) const
    {
        const auto& Items = bBag ? Bag : Chest;
        return Items.IsValidIndex(Item) ? Items[Item] : 0;
    }
};

// 绑定在玩家控制器上。箱子随本次会话创建，客户端不能指定其他玩家的容器。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHInventoryComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHInventoryComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    const FGHInventorySnapshot& GetSnapshot() const { return Snapshot; }
    int32 PreviewTransfer(uint8 Item, bool bToChest) const;
    void RequestTransfer(uint8 Item, bool bToChest);
    bool IsPending() const { return bPending || Snapshot.Revision < ConfirmedRevision; }
    FText GetTransferFeedback() const { return TransferFeedback; }
    bool ApplyMaterials(const GH::Inventory::FAmounts& Amounts, int32 ExpectedRevision, FText& Error);

protected:
    virtual void BeginPlay() override;

private:
    UPROPERTY(Replicated)
    FGHInventorySnapshot Snapshot;

    UFUNCTION(Server, Reliable)
    void ServerTransfer(uint8 Item, bool bToChest, int32 ExpectedRevision);

    UFUNCTION(Client, Reliable)
    void ClientTransferResult(uint8 Item, int32 Moved, int32 ServerRevision);

    bool bPending = false;
    FText TransferFeedback;
    int32 ConfirmedRevision = 0;
};
