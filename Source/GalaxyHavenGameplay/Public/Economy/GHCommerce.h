#pragma once

#include "Components/ActorComponent.h"
#include "Production/GHFarm.h"
#include "GHCommerce.generated.h"

struct FGHCharacterRecord;
struct FGHJournal;

UENUM()
enum class EGHCommerceAction : uint8 { Refresh, Farm, SellRegional, List, Buy, Cancel, Claim };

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
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCommerceRequest
{
    GENERATED_BODY()
    UPROPERTY() EGHCommerceAction Action = EGHCommerceAction::Refresh;
    UPROPERTY() EGHFarmAction FarmAction = EGHFarmAction::BuildField;
    UPROPERTY() FGHFarmTerms FarmTerms;
    UPROPERTY() int64 Id = 0;
    UPROPERTY() int64 ExpiresAt = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int32 UnitPrice = 0;
    UPROPERTY() int32 Journal = 0;
    UPROPERTY() int32 Inventory = 0;
    UPROPERTY() int32 Layout = 0;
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
    inline constexpr int32 MaxQuantity = 99, MaxUnitPrice = 10000, SellerLimit = 8, ListingHours = 24;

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
    bool bWaiting = false;

private:
    double ClockOffset = 0.;
    UFUNCTION(Server, Reliable)
    void ServerRequest(const FGHCommerceRequest& Intent);
    UFUNCTION(Client, Reliable)
    void ClientResult(const TArray<FGHMarketEntry>& Rows, const FGHFarmTerms& Terms, const FText& Message, int64 ServerTime);
};
