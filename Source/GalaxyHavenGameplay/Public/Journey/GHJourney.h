#pragma once

#include "Components/ActorComponent.h"
#include "Action/GHActions.h"
#include "Action/GHMotionInput.h"
#include "Players/GHPlayerSession.h"
#include "Shared/GHAction.h"
#include "GHJourney.generated.h"

enum class EGHShape : uint8;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHStockCraftIntent
{
    GENERATED_BODY()
    UPROPERTY() uint8 Material = 0;
    UPROPERTY() uint8 Shape = 0;
    UPROPERTY() int32 Count = 0;
    bool operator==(const FGHStockCraftIntent&) const = default;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJourneyRequest
{
    GENERATED_BODY()
    UPROPERTY() EGHAction Action = EGHAction::Open;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 Journal = 0;
    UPROPERTY() int32 PlaceId = 0;
    UPROPERTY() int32 OrderId = 0;
    UPROPERTY() EGHOrder OrderStage = EGHOrder::Idle;
    UPROPERTY() int32 DefinitionId = 0;
    UPROPERTY() int32 CatalogVersion = 0;
    UPROPERTY() int32 Inventory = 0;
    UPROPERTY() int32 Layout = 0;
    UPROPERTY() int32 Resource = 0;
    UPROPERTY() int32 Building = 0;
    UPROPERTY() FGHMotionIntent Motion;
    // 与 Layout 版本配对，装备操作只提交来源格，穿戴位置与容量由专服决定。
    UPROPERTY() int32 EquipmentSlot = INDEX_NONE;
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

class UGHJourney;
// 等待工人到站时没有可发布的结果。落盘失败由调用方回失败回执。
DECLARE_DELEGATE_RetVal_TwoParams(TOptional<EGHResult>, FGHJourneyAuthority, UGHJourney&, const FGHJourneyRequest&);

// 只处理请求、预测编号、去重和回执，既不持有玩家权益，也不负责业务提交。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHJourney : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHJourney();
    virtual void InitializeComponent() override;
    const FGHJournal& State() const { return Session->State(); }
    void ResetClientRequests();
    // 保留连接上最后的业务记录。换绑后不再等旧版本复制，也不显示旧操作的反馈。
    const FGHReceipt& Last() const { return Reply; }
    const FGHReceipt* LastInSession() const { return Reply.Id > DiscardThrough ? &Reply : nullptr; }
    bool AwaitingReceipt() const { return Sent.Id > Reply.Id && IsCurrentRequest(); }
    const FGHReceipt* Feedback() const
    {
        return Reply.Id == Sent.Id && Reply.Action == Sent.Action && IsCurrentRequest() ? &Reply : nullptr;
    }
    int32 Send(EGHAction Action, int32 PressId = 0, AActor* Target = nullptr);
    int32 SendDefinition(EGHAction Action, int32 DefinitionId);
    int32 SendWork(int32 PlaceId, int32 RecipeId);
    int32 SendEquipment(int32 From);
    int32 SendStockCraft(uint8 Material, EGHShape Shape, int32 Count);
    const FGHJourneyRequest& LastRequest() const { return Sent; }
    UFUNCTION(Server, Reliable) void ServerAct(FGHJourneyRequest Request);
    static FGHJourneyAuthority Authority;
    UGHPlayerSession* BoundSession() const
    {
        return Binding && IsRegistered() && IsValid(Session) && Binding == Session->BindingId() ? Session.Get() : nullptr;
    }
    // 每个连接仅保留一笔等待工人到站的请求，换绑后立即失效。
    bool HasPendingWork() const { return PendingWork.Id && BoundSession(); }
    bool HasPendingWork(int32 Id) const { return Id == PendingWork.Id && HasPendingWork(); }
    bool DeferWork(const FGHJourneyRequest& Request);

private:
    friend class FGHJourneyService;
    void PublishWorkReceipt(int32 Id, EGHResult Result);
    bool IsCurrentRequest() const { return Sent.Id > DiscardThrough && Sent.Motion.Resolve(GetOwner()); }
    int32 Submit(FGHJourneyRequest Request, int32 PressId = 0, AActor* Target = nullptr);
    UPROPERTY(Transient) TObjectPtr<UGHPlayerSession> Session;
    FGHReceipt Reply;
    FGHJourneyRequest Sent;
    int32 DiscardThrough = 0;
    FGHJourneyRequest PendingWork;
    uint32 Binding = 0;
    void Respond(const FGHJourneyRequest& Request, TOptional<EGHResult> Result);
    FGHMotionInput Input;
    friend class FGHFieldHuntTest;
    friend class FGHWorkOrderNetworkTest;
    struct FCached { FGHJourneyRequest Request; FGHReceipt Receipt; };
    TArray<FCached> Receipts;
    int32 Highest = 0; // 专服已接收的最大请求号，包含尚未完成的代工。
    UFUNCTION(Client, Reliable) void ClientReceipt(FGHReceipt Receipt);
};
