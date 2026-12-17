#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GHInventoryComponent.generated.h"

USTRUCT()
struct FGHInventorySnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Bag = 0;

    UPROPERTY()
    int32 Chest = 0;

    UPROPERTY()
    int32 Revision = 0;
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
    int32 GetCapacity() const;
    int32 GetBatchSize() const;
    int32 PreviewTransfer(bool bToChest) const;
    void RequestTransfer(bool bToChest);
    bool IsPending() const { return bPending || Snapshot.Revision < ConfirmedRevision; }
    int32 GetLastMoved() const { return LastMoved; }

protected:
    virtual void BeginPlay() override;

private:
    UPROPERTY(Replicated)
    FGHInventorySnapshot Snapshot;

    UFUNCTION(Server, Reliable)
    void ServerTransfer(bool bToChest, int32 Requested, int32 ExpectedRevision);

    UFUNCTION(Client, Reliable)
    void ClientTransferResult(int32 Moved, int32 ServerRevision);

    bool bPending = false;
    int32 LastMoved = -1;
    int32 ConfirmedRevision = 0;
};
