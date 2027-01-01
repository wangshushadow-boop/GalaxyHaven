#pragma once

#include "Components/ActorComponent.h"
#include "Action/GHActorIntent.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Production/GHFarm.h"
#include "GHCommerce.generated.h"

struct FGHCharacterRecord;
struct FGHJournal;

UENUM()
enum class EGHCommerceAction : uint8 { Refresh, Farm, SellRegional, List, Buy, Ship, Receive, Cancel, Claim, Pickup };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDeliveryTerms
{
    GENERATED_BODY()
    UPROPERTY() FString Origin;
    UPROPERTY() FString Destination;
    UPROPERTY() int32 Fee = 0;
    UPROPERTY() int32 Seconds = 0;
    UPROPERTY() int32 Pending = 0;

    bool operator==(const FGHDeliveryTerms&) const = default;
};

// 区域行显示剩余收购量，玩家行按整单成交。客户端只看到是否属于本人，不下发账号。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMarketEntry
{
    GENERATED_BODY()
    UPROPERTY() int64 Id = 0;
    UPROPERTY() int64 ExpiresAt = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int32 UnitPrice = 0;
    UPROPERTY() bool bMine = false;
    UPROPERTY() bool bRegional = false;
    UPROPERTY() bool bSold = false;
    UPROPERTY() FGHDeliveryTerms Delivery;
    UPROPERTY() int64 ArrivesAt = 0;
    UPROPERTY() bool bExpired = false;
    UPROPERTY() bool bArrived = false;
    UPROPERTY() bool bAvailable = false;

    // 已售单只对待收款的卖家和待签收或取货的买家可见。
    bool Incoming() const { return bSold && !bMine; }

    // 两端用同一份规则解释报价。提交时专服重新读单、报价并校验意图。
    EGHCommerceAction ActionAt(int64 Now) const
    {
        using A = EGHCommerceAction;
        if (!bAvailable) return A::Refresh;
        if (Delivery.Pending) return A::Pickup;
        if (bMine) return bSold || bExpired || Now >= ExpiresAt ? A::Claim : A::Cancel;
        if (Incoming()) return bArrived ? A::Receive : A::Refresh;
        if (bExpired || Now >= ExpiresAt) return A::Refresh;
        if (bRegional) return A::SellRegional;
        return Delivery.Origin == Delivery.Destination ? A::Buy : A::Ship;
    }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCommerceRequest
{
    GENERATED_BODY()
    UPROPERTY() EGHCommerceAction Action = EGHCommerceAction::Refresh;
    UPROPERTY() EGHFarmAction FarmAction = EGHFarmAction::BuildField;
    UPROPERTY() FGHFarmTerms FarmTerms;
    UPROPERTY() FGHDeliveryTerms Delivery;
    UPROPERTY() int64 Id = 0;
    UPROPERTY() int64 ExpiresAt = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int32 UnitPrice = 0;
    UPROPERTY() FGHAssetVersion Assets;
};

USTRUCT()
struct FGHRegionalDemand
{
    GENERATED_BODY()
    UPROPERTY() FString PlanetId;
    UPROPERTY() FString Item;
    UPROPERTY() int32 UnitPrice = 0;
};

namespace GH::Commerce
{
    GALAXYHAVENGAMEPLAY_API TConstArrayView<FGHRegionalDemand> Demand();
    inline constexpr int32 MaxQuantity = 99, MaxUnitPrice = 10000, SellerLimit = 8, ShipmentLimit = 8, ListingHours = 24;

    DECLARE_DELEGATE_RetVal_FourParams(bool, FRead, uint32, int32, const FString&, TArray<FGHMarketEntry>&);
    DECLARE_DELEGATE_RetVal_SixParams(FString, FTrade, uint32, int32, const FString&, const FGHCommerceRequest&,
        FGHCharacterRecord&, const FGHJournal&);
    extern GALAXYHAVENGAMEPLAY_API FRead Read;
    extern GALAXYHAVENGAMEPLAY_API FTrade Trade;
}

// 市场列表仅在打开、刷新或操作后发送。生产状态随角色当前星球的工位一起复制。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHCommerceComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHCommerceComponent();
    void Request(FGHCommerceRequest Intent);
    int64 Now() const;
    TArray<FGHMarketEntry> Entries;
    FGHFarmTerms FarmTerms;
    FText Feedback;
    int32 Revision = 0;
    bool IsWaiting() const { return Pending.IsWaiting(GetOwner()); }
    DECLARE_DELEGATE_ThreeParams(FAuthority, UGHCommerceComponent&, const FGHActorIntent&, const FGHCommerceRequest&);
    static FAuthority Authority;

private:
    friend class FGHFarmAuthorityTest;
    friend class FGHShipPilotTest;
    friend class FGHCommerceAuthority;
    FGHPendingRequest Pending;
    double ClockOffset = 0.;
    UFUNCTION(Server, Reliable)
    void ServerRequest(const FGHActorIntent& Actor, const FGHCommerceRequest& Intent);
    UFUNCTION(Client, Reliable)
    void ClientResult(const FGHActorIntent& Actor, const TArray<FGHMarketEntry>& Rows,
        const FGHFarmTerms& Terms, const FText& Message, int64 ServerTime);
};
