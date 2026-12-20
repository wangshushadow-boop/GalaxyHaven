#pragma once

#include "Engine/DataTable.h"
#include "GHBusinessDefaults.generated.h"

USTRUCT()
struct FGHBusinessDefaultRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    // 保留文本，防止导入器将整数的小数部分或无效后缀静默截断。
    UPROPERTY() FString Value;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

namespace GH::Data
{
    struct FRegistry;
    void RegisterBusiness(FRegistry& Registry);
    FString BuildBusinessDefaults(TConstArrayView<FGHBusinessDefaultRow> Rows, TArray<double>& InOut);
    FString ReadBusinessDefaults(TArray<double>& InOut);
}
