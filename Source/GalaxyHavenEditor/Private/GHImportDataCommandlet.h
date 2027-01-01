#pragma once

#include "Commandlets/Commandlet.h"
#include "GHImportDataCommandlet.generated.h"

// 用 -run=GHImportData 更新业务资产，-CheckOnly 只核对生成结果。
UCLASS()
class UGHImportDataCommandlet final : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
