#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Action/GHActions.h"
#include "Inventory/GHBagSlots.h"
#include "GHJourney.generated.h"

class AGHTrainingBeast;
class AGHWildBeast;
class UGHJourney;
namespace GH::Building { struct FPiece; }
enum class EGHShape : uint8;

UENUM()
enum class EGHAction : uint8
{
    Open, Harvest, Mine, Start, Collect, Craft, Wear, Remove, BuildMill,
    Accept, Hunt, Attack, TurnIn, Loot, SellMetal, SellWood, BuyBrick, BuyMetal, Learn, Dash,
    Charge, ReleaseCharge, CancelCharge, Mount, Dismount, Guard, MultiHit,
    Trade, StartRecipe, CraftRecipe, StockCraft
};

UENUM()
enum class EGHResult : uint8
{
    Success, Invalid, Stale, TooFar, NoRoom, Missing, Busy, NotReady, Depleted, Funds,
    Already, Cooldown, NoTarget, NoFloor, Blocked, Exhausted
};

UENUM()
enum class EGHOrder : uint8 { Idle, Running, Ready, Refund, Collected };

UENUM()
enum class EGHQuest : uint8 { Available, Active, Ready, Claimed };

// 同一地表的公共营地与个人设施。库存、工单明细和掉落不在公共 Actor 上。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHFieldStation : public AActor
{
    GENERATED_BODY()
public:
    AGHFieldStation();
    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDisplay, AGHFieldStation&, bool /*只更新运转*/);
    static FOnDisplay Display;
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY(Replicated) int32 Wood = 1;
    UPROPERTY(Replicated) int32 Metal = 3;
    UPROPERTY(ReplicatedUsing=RefreshDisplay) int32 Revision = 1;
    UPROPERTY(ReplicatedUsing=RefreshWorkArea) int32 FloorId = 0;
    UPROPERTY(Replicated) int32 FacilityId = 0;
    static constexpr double WorkHeight = 65.;
    static FVector WorkExtent() { return FVector(70,55,60); }
    // 选址只产生候选台面。施工和服役都需要校验整个足迹的实际接地覆盖。
    static TOptional<FTransform> MillPose(const GH::Building::FPiece& Base);
    static bool MillSupport(const FTransform& Pose, TConstArrayView<GH::Building::FPiece> Parts, TArray<int32>& Supports);
    void SetMillFloor(int32 Id, int32 DefinitionId, TArray<int32> Supports);
    UPROPERTY(Replicated) TObjectPtr<AGHTrainingBeast> Beast;
    bool IsOperating() const { return OperatingSince >= 0.; }
    double OperationStart() const { return OperatingSince; }
    bool InReach(const APawn& Player) const;
    bool HasSupport() const;
    void Take(bool bWood, int32 Remaining);
    static bool InUse(UWorld& World, int32 Id);
    uint64 SessionSeed = 0;
    TWeakObjectPtr<UGHJourney> Operator;
private:
    friend class UGHJourney;
    friend class FGHJourneyService;
    // 加工和待领取期间都保护实际覆盖安装面的所有构件。
    UPROPERTY(Replicated) TArray<int32> MillMembers;
    // 接触复核使用精确安装面，避免 Actor 出生位置的网络量化导致误判。
    UPROPERTY(Replicated) FTransform MillMount = FTransform::Identity;
    int32 CheckedRevision = 0;
    UPROPERTY(Replicated) bool bMillInUse = false;
    // 专服为每个会话只保存正在本机加工的工单号。客户端只收到运转起点，负数表示停机。
    TMap<TWeakObjectPtr<UGHJourney>, int32> ActiveOrders;
    void SetOperating(UGHJourney& Session, bool bRunning);
    UPROPERTY(ReplicatedUsing=RefreshOperation) double OperatingSince = -1.;
    UFUNCTION() void RefreshOperation();
    int64 LastWood = 0;
    int64 LastMetal = 0;
    int64 WoodDelayMs = 5000;
    int64 MetalDelayMs = 5000;
    UFUNCTION() void RefreshDisplay();
    UFUNCTION() void RefreshWorkArea();
    UPROPERTY() TObjectPtr<class UBoxComponent> WorkArea;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJournal
{
    GENERATED_BODY()
    UPROPERTY() int32 Revision = 1;
    // 只在专服记录这些数据最后变更时的日志版本。客户端仍只提交自己读到的 Revision。
    UPROPERTY(NotReplicated) int32 WalletChanged = 1;
    UPROPERTY(NotReplicated) int32 QuestChanged = 1;
    UPROPERTY(NotReplicated) int32 LootChanged = 1;
    UPROPERTY(NotReplicated) int32 FacilityChanged = 1;
    UPROPERTY() int64 Balance = 0;
    UPROPERTY() EGHQuest Quest = EGHQuest::Available;
    // 每人同时跟踪一份委托。接单时锁定目标和报酬，已交单编号在本局内保留。
    UPROPERTY() int32 QuestId = 0;
    UPROPERTY() int32 QuestMonsterId = 0;
    UPROPERTY() FString QuestLabel;
    UPROPERTY() int32 QuestTarget = 0;
    UPROPERTY() int32 QuestProgress = 0;
    UPROPERTY() int32 QuestReward = 0;
    UPROPERTY() TArray<int32> ClaimedQuests;
    UPROPERTY() EGHOrder Order = EGHOrder::Idle;
    UPROPERTY() int32 OrderId = 0;
    UPROPERTY() int32 OrderDefinitionId = 0;
    // 开工时按库存材料索引锁定投入和产出。失去设施后仍按原工单结算。
    UPROPERTY() int32 OrderFacilityId = 0;
    UPROPERTY() TArray<int32> OrderInputs;
    UPROPERTY() TArray<int32> OrderOutputs;
    int32 Consumed(int32 Item) const { return OrderInputs.IsValidIndex(Item) ? OrderInputs[Item] : 0; }
    int32 Produced(int32 Item) const { return OrderOutputs.IsValidIndex(Item) ? OrderOutputs[Item] : 0; }
    UPROPERTY() int32 OrderDurationMs = 0;
    UPROPERTY() double EndTime = 0;
    UPROPERTY() int32 PendingLoot = 0;
    UPROPERTY() int32 LootMaterial = INDEX_NONE;
    UPROPERTY() int32 LootAmount = 0;
    UPROPERTY() int32 LootTableId = 0;
    UPROPERTY() int32 LootVersion = 0;
    UPROPERTY() TArray<int32> LearnedSkills;
    bool KnowsSkill(int32 Id) const { return LearnedSkills.Contains(Id); }
    UPROPERTY() TObjectPtr<AGHFieldStation> Camp;
    UPROPERTY() TObjectPtr<AGHFieldStation> Mill;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJourneyRequest
{
    GENERATED_BODY()
    UPROPERTY() EGHAction Action = EGHAction::Open;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 Journal = 0;
    UPROPERTY() int32 OrderId = 0;
    UPROPERTY() EGHOrder OrderStage = EGHOrder::Idle;
    UPROPERTY() int32 DefinitionId = 0;
    UPROPERTY() int32 CatalogVersion = 0;
    UPROPERTY() int32 Inventory = 0;
    UPROPERTY() int32 Layout = 0;
    UPROPERTY() int32 Resource = 0;
    UPROPERTY() int32 Building = 0;
    UPROPERTY() int32 Encounter = 0;
    UPROPERTY() int32 ChargeId = 0;
    UPROPERTY() uint8 StockMaterial = 0;
    UPROPERTY() uint8 StockShape = 0;
    UPROPERTY() int32 StockCount = 0;
    // 按下和换装来自不同可靠通道，不能用后到的请求触发另一件装备。
    UPROPERTY() uint8 PressEntry = uint8(GH::Pack::EEntry::Empty);
    // 只提交目标与生命代次，服务端复核双方身份、距离和遮挡。
    UPROPERTY() TObjectPtr<AGHPlanetCharacter> Fighter;
    UPROPERTY() TObjectPtr<AGHTrainingBeast> TrainingTarget;
    UPROPERTY() TObjectPtr<AGHWildBeast> WildTarget;
    UPROPERTY() int32 Life = 0;
    UPROPERTY() int64 PriceVersion = 1;
    bool operator==(const FGHJourneyRequest&) const = default;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHReceipt
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHAction Action = EGHAction::Open;
    UPROPERTY() EGHResult Result = EGHResult::Invalid;
    UPROPERTY() int32 DefinitionId = 0;
    UPROPERTY() int32 CatalogVersion = 0;
    UPROPERTY() int32 Revision = 0;
    UPROPERTY() int32 Inventory = 0;
    UPROPERTY() int32 Layout = 0;
    UPROPERTY() bool bReplay = false;
    UPROPERTY() FGHActionFrame Motion;
};

DECLARE_DELEGATE_RetVal_TwoParams(EGHResult, FGHJourneyAuthority, UGHJourney&, const FGHJourneyRequest&);

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHJourney : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHJourney();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    const FGHJournal& State() const { return Journal; }
    const FGHReceipt& Last() const { return Reply; }
    int32 Send(EGHAction Action, int32 PressId = 0, AGHBeast* Target = nullptr);
    int32 SendDefinition(EGHAction Action, int32 DefinitionId);
    int32 SendSkill(EGHAction Action, int32 SkillId);
    int32 SendQuest(int32 QuestId);
    int32 SendStockCraft(uint8 Material, EGHShape Shape, int32 Count);
    const FGHJourneyRequest& LastRequest() const { return Sent; }
    UFUNCTION(Server, Reliable) void ServerAct(FGHJourneyRequest Request);
    static FGHJourneyAuthority Authority;

private:
    friend class FGHJourneyService;
    friend class FGHOrderLossTest;
    friend class FGHQuestRewardsTest;
    friend class FGHProductionPoseTest;
    int32 SendIntent(EGHAction Action, int32 DefinitionId, int32 PressId, AGHBeast* Target,
        uint8 StockMaterial = 0, uint8 StockShape = 0, int32 StockCount = 0);
    UPROPERTY(Replicated) FGHJournal Journal;
    FGHReceipt Reply;
    FGHJourneyRequest Sent;
    TWeakObjectPtr<AGHPlanetCharacter> PredictingPawn;
    int32 FirstPawnRequest = 0;
    int32 ChargeRequest = 0;
    TWeakObjectPtr<AGHBeast> ChargeTarget;
    int32 ChargeEncounter = 0;
    int32 ChargeLife = 0;
    struct FCached { FGHJourneyRequest Request; FGHReceipt Receipt; };
    TArray<FCached> Receipts;
    int32 Highest = 0;
    int32 LastDefeat = 0;
    int32 LastWildDefeat = 0;
    struct FDrop { uint64 DrawId; int32 TableId; int32 TableVersion; int32 Material; int32 Amount; };
    TArray<FDrop> Drops;
    void RefreshLoot(FGHJournal& State) const;
    FTimerHandle OrderTimer;
    bool bAtMill = false;
    UFUNCTION(Client, Reliable) void ClientReceipt(FGHReceipt Receipt);
    void SetOperating(bool bRunning);
    void FinishOrder();
    void MillLost();
    friend class AGHFieldStation;
};
