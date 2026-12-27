#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Action/GHActions.h"
#include "Journey/GHJourneyCommand.h"
#include "Journey/GHJourneyState.h"
#include "Journey/GHFieldStation.h"
#include "Journey/GHJourneyInput.h"
#include "Journey/GHProductionRuntime.h"
#include "Journey/GHRewardQueue.h"
#include "GHJourney.generated.h"

class UGHJourney;
enum class EGHShape : uint8;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJournal
{
    GENERATED_BODY()
    UPROPERTY() int32 Revision = 1;
    bool CanAdvance(TOptional<EGHAction> Action = {}) const;
    // 只在专服记录这些数据最后变更时的日志版本。客户端仍只提交自己读到的 Revision。
    UPROPERTY(NotReplicated) int32 WalletChanged = 1;
    UPROPERTY(NotReplicated) int32 QuestChanged = 1;
    UPROPERTY(NotReplicated) int32 LootChanged = 1;
    UPROPERTY(NotReplicated) int32 FacilityChanged = 1;
    UPROPERTY() FGHWallet Wallet;
    UPROPERTY() FGHQuestProgress Quest;
    UPROPERTY() FGHProductionOrder Order;
    UPROPERTY() FGHLootSummary Loot;
    UPROPERTY() FGHSkillBook Skills;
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
    UPROPERTY() FGHMotionIntent Motion;
    UPROPERTY() FGHStockCraftIntent Stock;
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
    int32 SendStockCraft(uint8 Material, EGHShape Shape, int32 Count);
    const FGHJourneyRequest& LastRequest() const { return Sent; }
    UFUNCTION(Server, Reliable) void ServerAct(FGHJourneyRequest Request);
    static FGHJourneyAuthority Authority;

private:
    friend class FGHJourneyService;
    friend class FGHOrderLossTest;
    friend class FGHQuestRewardsTest;
    friend class FGHProductionPoseTest;
    int32 Submit(FGHJourneyRequest Request, int32 PressId = 0, AGHBeast* Target = nullptr);
    UPROPERTY(Replicated) FGHJournal Journal;
    FGHReceipt Reply;
    FGHJourneyRequest Sent;
    FGHJourneyInput Input;
    struct FCached { FGHJourneyRequest Request; FGHReceipt Receipt; };
    TArray<FCached> Receipts;
    int32 Highest = 0;
    FGHRewardQueue Rewards;
    FGHProductionRuntime Production;
    UFUNCTION(Client, Reliable) void ClientReceipt(FGHReceipt Receipt);
    friend struct FGHProductionRuntime;
    friend class FGHQuestRewards;
    friend class AGHFieldStation;
};
