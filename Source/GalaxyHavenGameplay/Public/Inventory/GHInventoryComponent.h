#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/GHBagSlots.h"
#include "Inventory/GHStorageChest.h"
#include "Inventory/GHGroundItem.h"
#include "Settings/GHRuleDefaults.h"
#include "GHInventoryComponent.generated.h"

enum class EGHParam : uint16;
enum class EGHShape : uint8;
namespace GH::Building { struct FConstructionCost; }

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHInventorySnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<int32> Bag;

    UPROPERTY()
    TArray<int32> Chest;

    // 随身仓只存标准方材。拆除回收的原料小数不生成背包格。
    UPROPERTY() TArray<int32> Stock;
    UPROPERTY() TArray<int32> Fractions;
    int32 StockCount(uint8 Material, EGHShape Shape) const;
    int32 MaxStockCraft(uint8 Material, EGHShape Shape) const;
    bool PlanStockCraft(uint8 Material, EGHShape Shape, int32 Count);
    bool PlanConstruction(const GH::Building::FConstructionCost& Cost);

    UPROPERTY()
    FGHBagLayout Layout;

    UPROPERTY()
    int32 Revision = 0;

    // 由开发测试服设置，普通服继续按材料表结算。
    UPROPERTY()
    bool bFreeTerrain = false;

    UPROPERTY() int32 WoodLimit = GH::Defaults::WoodLimit;
    UPROPERTY() int32 MaterialLimit = GH::Defaults::MaterialLimit;

    int32 Limit(uint8 Item) const
    {
        return bFreeTerrain && Item >= GH::Inventory::Soil && Item <= GH::Inventory::CopperOre ?
            MAX_int32 : Item == GH::Inventory::Wood ? WoodLimit : MaterialLimit;
    }

    int32 Quantity(int32 Item, bool bBag = true) const
    {
        const auto& Items = bBag ? Bag : Chest;
        return Items.IsValidIndex(Item) ? Items[Item] : 0;
    }

    bool CanReceiveMaterial(uint8 Item) const
    {
        if (!Bag.IsValidIndex(Item)) return false;
        const int32 Current = Bag[Item];
        return Current < Limit(Item) && (Current > 0 || Layout.FreeSlot() != INDEX_NONE);
    }

    // 只更改调用方持有的候选副本。多项变化共用一次版本递增。
    bool PlanMaterials(const GH::Inventory::FAmounts& Deltas, bool bCraftSurveyPack = false);
    bool PlanSurveyPack(bool bEquip);
};

// 绑定在玩家控制器上。建造后才有容器，客户端不能指定其他玩家的箱子。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHInventoryComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHInventoryComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    const FGHInventorySnapshot& GetSnapshot() const { return Snapshot; }
    bool CommitSnapshot(FGHInventorySnapshot&& Next, int32 ExpectedRevision, int32 ExpectedLayoutVersion);
    UFUNCTION(Server, Reliable)
    void ServerDrop(int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard);
    UFUNCTION(Server, Reliable)
    void ServerPickUp(AGHGroundItem* Item, int32 DrawRequest = 0);
    AGHGroundItem* NearestItem() const;
    int32 ArrowCount() const { return Arrows; }
    bool SpendArrow();
    int32 AmmoCount() const { return Ammo; }
    int32 TakeAmmo(int32 Requested);
    UFUNCTION(Server, Reliable)
    void ServerMakeArrows(int32 ExpectedRevision);
    bool HasChest() const { return IsValid(Storage); }
    bool CanAccessChest() const;
    int32 ChestCost() const;
    UFUNCTION(Server, Reliable)
    void ServerBuildChest(int32 ExpectedRevision, int32 ExpectedWoodCost);
    UFUNCTION(Server, Reliable)
    void ServerMove(int32 From, int32 To, int32 Amount, int32 LayoutVersion);
    UFUNCTION(Server, Reliable)
    void ServerSort(int32 LayoutVersion);
    int32 PreviewTransfer(uint8 Item, bool bToChest) const;
    void RequestTransfer(uint8 Item, bool bToChest);
    bool IsPending() const { return bPending || Snapshot.Revision < ConfirmedRevision; }
    FText GetTransferFeedback() const { return TransferFeedback; }
    bool ApplyConstruction(const GH::Building::FConstructionCost& Cost, int32 ExpectedRevision, FText& Error);
    bool ApplyMaterials(const GH::Inventory::FAmounts& Amounts, int32 ExpectedRevision, FText& Error);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    // 箭袋和通用备弹只随控制器同步给自己，独立于材料事务，旧工单不能还原弹药。
    UPROPERTY(Replicated) int32 Arrows = 0;
    UPROPERTY(Replicated) int32 Ammo = 0;
    void RefreshLimits(EGHParam Id);
    void SetArrows(int32 Count);
    UFUNCTION(Client, Reliable)
    void ClientRefill(const FText& Message);
    UPROPERTY(Replicated)
    FGHInventorySnapshot Snapshot;
    UPROPERTY(Replicated)
    TObjectPtr<AGHStorageChest> Storage;

    UFUNCTION(Client, Reliable)
    void ClientChestResult(bool bBuilt);

    UFUNCTION(Client, Reliable)
    void ClientDropResult(bool bSuccess);

public:
    FText DropFeedback;

    UFUNCTION(Server, Reliable)
    void ServerTransfer(uint8 Item, bool bToChest, int32 ExpectedRevision);

    UFUNCTION(Client, Reliable)
    void ClientTransferResult(uint8 Item, int32 Moved, int32 ServerRevision);

    bool bPending = false;
    FText TransferFeedback;
    int32 ConfirmedRevision = 0;
};
