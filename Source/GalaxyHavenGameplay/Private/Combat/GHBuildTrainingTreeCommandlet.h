#pragma once

#include "Commandlets/Commandlet.h"
#include "GHBuildTrainingTreeCommandlet.generated.h"

// 在编辑器中以 -run=GHBuildTrainingTree 重新生成训练兽状态树。
UCLASS()
class UGHBuildTrainingTreeCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
