#pragma once

#include "Engine/DataTable.h"
#include "Economy/GHCommerce.h"
#include "Debug/GHDebug.h"
#include "GHBusinessDefaults.generated.h"

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHOfferBinding : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    UPROPERTY() EGHOfferField Field = EGHOfferField::None;
    UPROPERTY() FString Material;
    UPROPERTY() FString Label;
};

UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API UGHOfferTuning final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) int32 FirstRentGoal = 0;
    UPROPERTY(Config) int32 HomePrice = 0;
    UPROPERTY(Config) int32 RentDays = 0;
    UPROPERTY(Config) int32 FieldSeconds = 0;
    UPROPERTY(Config) int32 PenSeconds = 0;
    UPROPERTY(Config) int32 FarmHirePrice = 0;
    UPROPERTY(Config) TArray<FGHRegionalDemand> RegionalDemand;
    UPROPERTY(Config) TArray<FGHOfferBinding> Bindings;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBusinessDefaultRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    // 保留文本，防止导入器将整数的小数部分或无效后缀静默截断。
    UPROPERTY() FString Value;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

namespace GH::Debug
{
    const FString& BindingError();
}

namespace GH::Data
{
    struct FRegistry;
    GALAXYHAVENGAMEPLAY_API void RegisterBusiness(FRegistry& Registry);
    GALAXYHAVENGAMEPLAY_API FString ValidateRegionalDemand(TConstArrayView<FGHRegionalDemand> Rows);
    GALAXYHAVENGAMEPLAY_API FString BuildBusinessDefaults(TConstArrayView<FGHBusinessDefaultRow> Rows, TArray<double>& InOut);
    GALAXYHAVENGAMEPLAY_API FString ReadBusinessRows(TArray<FGHBusinessDefaultRow>& Rows);
    GALAXYHAVENGAMEPLAY_API FString ReadBusinessDefaults(TArray<double>& InOut);
}
