#pragma once

#include "CoreMinimal.h"
#include "Debug/GHParamId.h"
#include "GHJourneyCatalog.generated.h"

// 专服解析配置一次。复制给客户端的是经过校验的公开条目，不含任何库存或个人状态。
UENUM()
enum class EGHJourneyKind : uint8 { Buy, Sell, Work, Craft, Facility };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJourneyNumber
{
    GENERATED_BODY()
    UPROPERTY() int32 Constant = 0;
    // 只有专服保留调参绑定，客户端只读随目录一起发布的有效值。
    UPROPERTY(NotReplicated) uint16 Parameter = uint16(EGHParam::Count);
    int32 Get(const UWorld* World) const;
};

USTRUCT()
struct FGHJourneyIngredient
{
    GENERATED_BODY()
    UPROPERTY() uint8 Item = 0;
    UPROPERTY() FGHJourneyNumber Quantity;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJourneyDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 SortOrder = 0;
    UPROPERTY() FString Label;
    UPROPERTY() EGHJourneyKind Kind = EGHJourneyKind::Buy;
    // 仅工单使用。0 表示原有通用工位，正数限定为对应的个人设施。
    UPROPERTY() int32 FacilityId = 0;
    UPROPERTY() uint8 Item = 0;
    UPROPERTY() FGHJourneyNumber Quantity;
    UPROPERTY() FGHJourneyNumber UnitPrice;
    UPROPERTY() FGHJourneyNumber DurationMs;
    UPROPERTY() TArray<FGHJourneyIngredient> Inputs;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJourneyCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() int32 TradeRevision = 0;
    UPROPERTY() int32 RecipeRevision = 0;
    UPROPERTY() TArray<FGHJourneyDefinition> Entries;
    void CaptureValues(const UWorld* World);
    const FGHJourneyDefinition* Find(int32 Id) const;
};

UCLASS(Config=Game)
class UGHJourneySettings final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) TArray<FString> Entries;
};

namespace GH::Journey
{
    // 返回非空诊断时 Out 保持不变。新目录只在新世界启动时载入。
    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHJourneyCatalog& Out);
    FString BuildCatalog(TConstArrayView<FString> Rows, FGHJourneyCatalog& Out);
}
