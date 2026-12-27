#pragma once

#include "Commandlets/Commandlet.h"
#include "GHBuildWildTreeCommandlet.generated.h"

#if WITH_EDITOR
namespace GH::AI
{
    enum class EWildTreeUpdate { CheckOnly, CreateMissing, Rebuild };
    bool PrepareWildTree(EWildTreeUpdate Update);
}
#endif

// 常规导入只补缺失的树。显式使用 -run=GHBuildWildTree -Rebuild 才覆盖已有战术树。
UCLASS()
class UGHBuildWildTreeCommandlet final : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
