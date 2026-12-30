#pragma once

#include "CoreMinimal.h"
#include "Debug/GHParamId.h"
#include "Shared/GHAction.h"
#include "GHOfferCatalog.generated.h"

namespace GH::Pack { struct FItemDefinition; }

// 专服解析配置一次。复制给客户端的是经过校验的公开条目，不含任何库存或个人状态。
UENUM()
enum class EGHOfferKind : uint8 { Buy, Sell, Work, Craft, Facility };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHOfferNumber
{
    GENERATED_BODY()
    UPROPERTY() int32 Constant = 0;
    // 只有专服保留调参绑定，客户端只读随目录一起发布的有效值。
    UPROPERTY(NotReplicated) uint16 Parameter = uint16(EGHParam::Invalid);
    int32 Get(const UWorld* World) const;
};

USTRUCT()
struct FGHOfferIngredient
{
    GENERATED_BODY()
    UPROPERTY() uint8 Item = 0;
    UPROPERTY() FGHOfferNumber Quantity;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHOffer
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 SortOrder = 0;
    UPROPERTY() FString Label;
    UPROPERTY() EGHOfferKind Kind = EGHOfferKind::Buy;
    // 空值为公共商品，定点商品仍随完整目录发布，供星图查询。
    UPROPERTY() FString PlanetId;
    // 仅工单使用。0 表示原有通用工位，正数限定为对应的个人设施。
    UPROPERTY() int32 FacilityId = 0;
    // 商品和配方发布物品目录中的稳定编号。设施没有产物。
    UPROPERTY() int32 ProductId = INDEX_NONE;
    UPROPERTY() int32 RequiredQuest = 0;
    UPROPERTY() FGHOfferNumber Quantity;
    UPROPERTY() FGHOfferNumber UnitPrice;
    UPROPERTY() FGHOfferNumber DurationMs;
    UPROPERTY() TArray<FGHOfferIngredient> Inputs;

    bool IsTrade() const { return Kind == EGHOfferKind::Buy || Kind == EGHOfferKind::Sell; }
    bool AvailableAt(const FString& Site) const { return PlanetId.IsEmpty() || PlanetId.Equals(Site, ESearchCase::CaseSensitive); }
    uint8 Material() const;
    const GH::Pack::FItemDefinition* EquipmentProduct() const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHOfferCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() int32 Revision = 0;
    UPROPERTY() TArray<FGHOffer> Entries;
    const FGHOffer* Find(int32 Id) const;
    void CaptureValues(const UWorld* World, int32 NewRevision);
};

// 共用材料、数值和展示格式。编号、配置版本、调价版本和装载结果均按领域隔离。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHOffers
{
    GENERATED_BODY()
    UPROPERTY() FGHOfferCatalog Shops;
    UPROPERTY() FGHOfferCatalog Recipes;
    UPROPERTY() FGHOfferCatalog Facilities;
    bool CanProcessAtCamp(uint8 Material) const;
    const FGHOfferCatalog& For(EGHAction Action) const;
    bool CaptureValues(const UWorld* World, bool bOnlyChanged = false);
};

namespace GH::Offers
{
    // 独立发布校验通过的领域。错误信息指出未发布的配置。
    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHOffers& Out);
    inline constexpr int32 RulesVersion = 1;
    // 接单和学习传入已核对的目录版本，交易和生产各有独立调价版本。
    GALAXYHAVENGAMEPLAY_API int64 QuoteVersion(EGHAction Action, const UWorld* World, int32 CatalogVersion = 0);
    GALAXYHAVENGAMEPLAY_API bool MatchesAction(EGHAction Action, const FGHOffer& Entry, const FString& PlanetId);
    GALAXYHAVENGAMEPLAY_API const FGHOffer* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API const FGHOffer* ResolveDefinition(EGHAction Action, int32 Id, const FGHOffers& Catalogs,
        const FString& PlanetId = {});
}
