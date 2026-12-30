#pragma once

#include "Engine/DataTable.h"
#include "Economy/GHCommerce.h"
#include "Debug/GHDebug.h"
#include "GHBusinessDefaults.generated.h"

USTRUCT()
struct FGHOfferBinding : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    UPROPERTY() EGHOfferField Field = EGHOfferField::None;
    UPROPERTY() FString Material;
    UPROPERTY() FString Label;
};

UCLASS(Config=Game)
class UGHOfferTuning final : public UObject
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
struct FGHBusinessDefaultRow : public FTableRowBase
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
    void RegisterBusiness(FRegistry& Registry);
    FString ValidateRegionalDemand(TConstArrayView<FGHRegionalDemand> Rows);
    FString BuildBusinessDefaults(TConstArrayView<FGHBusinessDefaultRow> Rows, TArray<double>& InOut);
    FString ReadBusinessRows(TArray<FGHBusinessDefaultRow>& Rows);
    FString ReadBusinessDefaults(TArray<double>& InOut);
}
