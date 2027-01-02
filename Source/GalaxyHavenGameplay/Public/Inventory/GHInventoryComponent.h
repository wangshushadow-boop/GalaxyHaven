#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Action/GHActorIntent.h"
#include "Inventory/GHBagSlots.h"
#include "Inventory/GHStock.h"
#include "Inventory/GHStorageChest.h"
#include "Inventory/GHGroundItem.h"
#include "Interaction/GHInteraction.h"
#include "Settings/GHRuleDefaults.h"
#include "GHInventoryComponent.generated.h"

enum class EGHParam : uint16;
enum class EGHShape : uint8;
enum class EGHHomeRight : uint8;
struct FGHInventoryReservation;

UENUM()
enum class EGHDropSource : uint8 { Bag, Stock };

// 按钮显示的数量和库存版本一起提交，专服复核原库存与生产结算后的可转移量。
struct FGHChestPreview
{
    TWeakObjectPtr<AGHStorageChest> Target;
    FGHActorIntent Actor;
    int32 Revision = 0;
    GH::Inventory::FAmounts Held{}, Stored{}, Deposit{}, Withdraw{};
    EGHResult Blocked[2][GH::Inventory::ResourceCount]{};
    int32 Amount(uint8 Item, bool bToChest) const
    {
        return Item < Deposit.size() ? (bToChest ? Deposit : Withdraw)[Item] : 0;
    }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHInventorySnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<int32> Chest;

    // 随身仓只存标准方材。拆除回收的原料小数不生成背包格。
    UPROPERTY() TArray<int32> Stock;
    UPROPERTY() TArray<int32> Fractions;
    int32 StockCount(uint8 Material, EGHShape Shape) const;
    int32 StockPickupQuantity(int32 Slot, int32 Count) const;
    GH::Stock::FCraftQuote QuoteStockCraft(uint8 Material, EGHShape Shape, int32 Count,
        const FGHInventoryReservation& Pending) const;
    GH::Inventory::EChange PlanStockCraft(uint8 Material, EGHShape Shape, int32 Count);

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
        if (!bBag) return Chest.IsValidIndex(Item) ? Chest[Item] : 0;
        const auto Totals = Layout.Materials();
        return Totals && Item >= 0 && Item < GH::Inventory::MaterialCount() ? (*Totals)[Item] : 0;
    }

    // 按材料上限估算可收数量，格位和交付预留仍由库存计划校验。
    int32 ReceiveAmount(int32 Item, int32 Count) const;

    bool CanReceiveMaterial(uint8 Item, int32 Count = 1) const
    {
        using namespace GH::Inventory;
        if (Item >= MaterialCount() || Count <= 0 || Revision <= 0 ||
            Revision >= LastRegularVersion || Layout.Version >= LastRegularVersion) return false;
        const auto Totals = Layout.Materials();
        if (!Totals) return false;
        const int32 Current = (*Totals)[Item];
        return int64(Current) + Count <= Limit(Item) && (Current || Layout.FreeSlot() != INDEX_NONE);
    }

    bool CanTransfer() const
    {
        using namespace GH::Inventory;
        return Chest.Num() == MaterialCount() &&
            Revision > 0 && Revision < LastRegularVersion && Layout.Version > 0 && Layout.Version < LastRegularVersion;
    }

    // 清理材料同时消耗库存和格位版本。整理只消耗格位版本，须按整理后的状态重新计数。
    int32 ChangesLeft() const { return GH::Inventory::LastRegularVersion - FMath::Max(Revision, Layout.Version); }
    // 写入前决定是否需要试算，写入后的候选由 CanDeliver 按实际余量复核。
    bool NeedsDeliveryCheckAfterWrite() const;
    bool CanDeliver(TConstArrayView<int32> Amounts, const GH::Inventory::FAmounts& Gather = {}, int32 Extra = 0) const;

    // 只更改调用方持有的候选副本。多项变化共用一次版本递增。
    GH::Inventory::EChange PlanMaterials(const GH::Inventory::FAmounts& Deltas,
        GH::Inventory::EGrant Grant = GH::Inventory::EGrant::Materials,
        GH::Pack::EEntry Product = GH::Pack::EEntry::Empty);
    GH::Inventory::EChange PlanEquipment(int32 From, bool bEquip);
    // 配置装备只生成一次性的试算布局，不领取玩家初始物资。
    static TOptional<FGHBagLayout> PlanLoadout(TConstArrayView<uint8> Wear);
    GH::Inventory::EChange MoveSlot(int32 From, int32 To, int32 Amount, int32 ExpectedVersion);

private:
    friend struct FGHStockPayment;
    bool CanDeliverByClearing(TConstArrayView<int32> Amounts, const GH::Inventory::FAmounts& Gather, int32 Extra) const;
    GH::Inventory::EChange PrepareMaterials(TOptional<GH::Inventory::FAmounts> Totals,
        const GH::Inventory::FAmounts& Deltas, GH::Inventory::EGrant Grant, FGHBagLayout& Candidate,
        GH::Pack::EEntry Product = GH::Pack::EEntry::Empty) const;
};

// 仅在同步试算期间借用开工快照。每单只取成品或退料，多单分别结算。
struct GALAXYHAVENGAMEPLAY_API FGHInventoryReservation
{
    struct FDelivery { TConstArrayView<int32> Delivery, Alternative; };
    TArray<FDelivery, TInlineAllocator<2>> Orders;
    GH::Inventory::FAmounts Gather{};

    // 在可丢弃的候选背包上试算。只有物资变更和既有交付预留都通过，才可提交。
    GH::Inventory::EChange PlanMaterials(FGHInventorySnapshot& Candidate, const GH::Inventory::FAmounts& Delta) const
    {
        const auto Result = Candidate.PlanMaterials(Delta);
        return Result == GH::Inventory::EChange::Success ? Check(Candidate) : Result;
    }
    bool NeedsCheckAfterWrite(const FGHInventorySnapshot& Bag) const;
    GH::Inventory::EChange Check(const FGHInventorySnapshot& Bag,
        const FGHInventorySnapshot* BeforeGather = nullptr) const;
    // 仅供能逐份开采的点位使用，普通采集仍按原批量结算。
    int32 GatherLimit(const FGHInventorySnapshot& Bag, uint8 Material, int32 Count, int32 Space) const;
};

// 仅在同一次专服调用中有效。返料凑足整份时才生成背包布局。
struct FGHStockPayment
{
    GH::Inventory::EChange Prepare(const FGHInventorySnapshot& Source, const GH::Stock::FDelta& Cost);
    bool Apply(FGHInventorySnapshot& Target);

private:
    const FGHInventorySnapshot* PreparedFor = nullptr;
    GH::Stock::FCounts Stock{};
    GH::Inventory::FAmounts Fractions{};
    FGHBagLayout Layout;
    int32 Revision = 0;
    int32 LayoutVersion = 0;
};

// 弹药独立于材料结算，提交工单时不能覆盖期间的射击或装填。
USTRUCT()
struct FGHAmmunition
{
    GENERATED_BODY()
    UPROPERTY() int32 Arrows = 0;
    UPROPERTY() int32 Reserve = 0;
    UPROPERTY() TArray<uint8> Spent;
    bool operator==(const FGHAmmunition&) const = default;
};

struct FGHPlayerInventory
{
    FGHInventorySnapshot Snapshot;
    FGHAmmunition Ammo;
    TWeakObjectPtr<AGHStorageChest> Storage;
};

struct FGHLocalInventory
{
    TWeakObjectPtr<AGHStorageChest> Storage;
    TArray<int32> Chest;
    void Exchange(FGHPlayerInventory& Data)
    {
        Swap(Storage, Data.Storage);
        Swap(Chest, Data.Snapshot.Chest);
    }
};

// 在线时由当前控制器持有，离线时交还专服。箱体留在世界里。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHInventoryComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHInventoryComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // 交易时双向核对控制关系。接管和释放时 UE 还可能没有设置控制器的 Pawn。
    static UGHInventoryComponent* ForPlayer(const AGHPlanetCharacter& Pawn);
    void BindEquipment(AGHPlanetCharacter& Pawn);
    void UnbindEquipment(AGHPlanetCharacter& Pawn);
    void RestorePlayer(FGHPlayerInventory&& Saved);
    void ReleasePlayer(FGHPlayerInventory& Out);
    const FGHInventorySnapshot& GetSnapshot() const { return Snapshot; }
    // 校验通过后写入库存，同步提交其余已确认变更，最后才向穿戴和界面观察者发布。
    EGHResult CommitSnapshot(FGHInventorySnapshot&& Next, int32 ExpectedRevision, int32 ExpectedLayoutVersion,
        TFunctionRef<void()> CommitRelated, GH::Inventory::EGrant Grant = GH::Inventory::EGrant::Materials,
        const FGHInventoryReservation* Proposed = nullptr, TFunctionRef<bool()> Authorized = [] { return true; });
    // 营地与拖拽都按请求的格位版本定位装备，基于当前库存试算并复核交付预留。
    EGHResult ChangeWearables(const FGHActorAuthority& Wearer, int32 LayoutVersion,
        TFunctionRef<GH::Inventory::EChange(FGHInventorySnapshot&)> Plan);
    // 仅在角色与订单已共同落库后应用随身格位。存档内的空箱子不能覆盖当前星位。
    void PublishSavedLayout(FGHInventorySnapshot&& Saved);
    // 会话在同一份候选库存上处理存取前后的生产，库存组件统一校验并发布。
    DECLARE_DELEGATE_RetVal_FourParams(EGHResult, FCommitTransfer, UGHInventoryComponent&, const FGHActorAuthority&,
        TFunctionRef<EGHResult(FGHInventorySnapshot&)>, TFunctionRef<bool()>);
    FCommitTransfer CommitTransfer;
    // 恢复或容量变动时允许复工，日常检查和离线保存只结清到期批次。
    DECLARE_DELEGATE_OneParam(FSyncStock, bool);
    FSyncStock SyncStock;
    // 两端读取同一份会话权益。预览只读，提交时重新取得当前预留。
    DECLARE_DELEGATE_RetVal(FGHInventoryReservation, FReservations);
    FReservations Reservations;
    // 采集在库存校验通过后提交本次权益；拒绝时不发布背包、点位或地表改动。
    DECLARE_DELEGATE_RetVal_TwoParams(EGHResult, FCommitHarvest, const FGHInventorySnapshot&, const FGHInventorySnapshot&);
    FCommitHarvest CommitHarvest;
    // 控制器保留库存。当前角色在接管时订阅，只接收专服提交后的结果。
    DECLARE_DELEGATE_TwoParams(FWearChanged, uint8, bool);
    DECLARE_DELEGATE_OneParam(FArrowAvailabilityChanged, bool);
    FWearChanged WearChanged;
    FArrowAvailabilityChanged ArrowAvailabilityChanged;

    UFUNCTION(Server, Reliable)
    void ServerDrop(const FGHActorIntent& Intent, int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard);
    UFUNCTION(Server, Reliable)
    void ServerDropStock(const FGHActorIntent& Intent, uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision);
    EGHResult ConsumeMoveFailure()
    {
        const auto Failure = MoveFailure;
        MoveFailure = {};
        return Failure.AppliesTo(GetOwner()) ? Failure.Reason : EGHResult::Success;
    }
    bool ConsumeDropFailure(EGHDropSource Source)
    {
        FGHActorIntent Actor;
        return DropFailures.RemoveAndCopyValue(Source, Actor) && Actor.Resolve(GetOwner());
    }
    GH::Interaction::FOption PickupOption() const;
    EGHResult PickUp(AGHGroundItem* Item, int32 ExpectedCount, int32 DrawRequest = 0);
    int32 ArrowCount() const { return Ammo.Arrows; }
    bool SpendArrow();
    // 一次扣除整批木材，按箭袋余量入袋。返回零时材料和箭数都不变。
    int32 MakeArrows(int32 ExpectedRevision, int32 WoodCost, int32 Bundle, int32 Capacity, TFunctionRef<bool()> CanMake);
    int32 AmmoCount() const { return Ammo.Reserve; }
    const FGHAmmunition& Ammunition() const { return Ammo; }
    bool CommitMagazine(int32 Index, int32 Spent, int32 Loaded = 0);
    bool RestoreMagazine(int32 Index, int32 Spent, int32 Reserve);
    bool HasChest() const { return IsValid(Storage); }
    GH::Interaction::FOption ChestOption(FGHChestPreview* Out = nullptr) const;
    int32 ChestCost() const;
    UFUNCTION(Server, Reliable)
    void ServerBuildChest(const FGHActorIntent& Intent, int32 ExpectedRevision, int32 ExpectedWoodCost);
    UFUNCTION(Server, Reliable)
    void ServerMove(const FGHActorIntent& Intent, int32 From, int32 To, int32 Amount, int32 LayoutVersion);
    UFUNCTION(Server, Reliable)
    void ServerSort(const FGHActorIntent& Intent, int32 LayoutVersion);
    void RequestTransfer(uint8 Item, bool bToChest, const FGHChestPreview& View);
    void ResetClientRequests();
    bool IsPending() const
    {
        return (PendingTransfer.bWaiting || Snapshot.Revision < ConfirmedRevision) && PendingTransfer.Actor.Resolve(GetOwner());
    }
    // 回执只在到达时通知界面，不随库存保存或在下次开箱时重放。
    DECLARE_EVENT_OneParam(UGHInventoryComponent, FChestResult, EGHResult);
    DECLARE_EVENT_ThreeParams(UGHInventoryComponent, FTransferResult, uint8, int32, EGHResult);
    FChestResult ChestResult;
    FTransferResult TransferResult;
    GH::Inventory::EChange PrepareConstruction(const GH::Stock::FDelta& Cost, FGHStockPayment* Payment = nullptr) const;
    bool CommitConstruction(FGHStockPayment&& Payment, TFunctionRef<bool()> Authorized);
    bool ApplyMaterials(const GH::Inventory::FAmounts& Amounts, int32 ExpectedRevision, FText& Error,
        GH::Inventory::EGrant Grant = GH::Inventory::EGrant::Materials, TFunctionRef<bool()> Authorized = [] { return true; });

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    AGHPlanetCharacter* InteractionPawn(const FGHActorIntent& Intent, EGHHomeRight Right) const;
    FGHInventoryReservation PendingGrants() const
    {
        return Reservations.IsBound() ? Reservations.Execute() : FGHInventoryReservation{};
    }
    GH::Inventory::EChange ChangeInventory(TFunctionRef<GH::Inventory::EChange()> Change);
    void PublishLayout();
    friend struct FGHInventoryPlacement;
    friend class FGHFlightRecoveryTest;
    friend class FGHOrderLossTest;
    friend class FGHWorkOrderNetworkTest;
    EGHResult BuildChest(const FGHActorIntent& Intent, int32 ExpectedRevision, int32 ExpectedWoodCost);

    UPROPERTY(Replicated) FGHAmmunition Ammo;
    void RefreshLimits(EGHParam Id);
    UPROPERTY(Replicated)
    FGHInventorySnapshot Snapshot;
    UPROPERTY(Replicated)
    TObjectPtr<AGHStorageChest> Storage;

    UFUNCTION(Client, Reliable)
    void ClientChestResult(const FGHActorIntent& Intent, EGHResult Result);
    UFUNCTION(Client, Reliable)
    void ClientMoveRejected(const FGHActorIntent& Intent, EGHResult Reason);
    // 穿戴失败仅提示原角色，普通移堆和整理随背包。收到和显示时都要核对归属。
    struct FMoveFailure
    {
        FGHActorIntent Actor;
        EGHResult Reason = EGHResult::Success;
        bool AppliesTo(const AActor* Owner) const { return !Actor.Control || Actor.Resolve(Owner); }
    };
    FMoveFailure MoveFailure;

    bool TryDrop(const FGHActorIntent& Intent, int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard);
    bool TryDropStock(const FGHActorIntent& Intent, uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision);
    UFUNCTION(Client, Reliable)
    void ClientDropResult(const FGHActorIntent& Intent, EGHDropSource Source, bool bSuccess);

    // 可靠回执按来源保留最近一次未读失败，切页或库存同步不影响消费。
    TMap<EGHDropSource, FGHActorIntent> DropFailures;

    UFUNCTION(Server, Reliable)
    void ServerTransfer(const FGHActorIntent& Intent, uint32 RequestId, AGHStorageChest* Target, uint8 Item,
        bool bToChest, int32 Amount, int32 ExpectedRevision);

    UFUNCTION(Client, Reliable)
    void ClientTransferResult(const FGHActorIntent& Intent, uint32 RequestId, uint8 Item, int32 Moved, int32 ServerRevision, EGHResult Result);

    FGHClientRequest PendingTransfer;
    int32 ConfirmedRevision = 0;
};
