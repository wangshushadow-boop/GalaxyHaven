#pragma once

#include "AI/GHWildCost.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWildCostNet.h"

class UBoxComponent;

namespace GH::AI
{
    // 一次专服采样窗口。计时器和种群由模拟器管理，配置、采样资源和报告随本轮结束释放。
    struct FWildCostRun
    {
        bool Configure(bool bConflictingOptions);
        void WriteReport() const;
        void Reset(UWorld& World);

        FString Mode;
        int32 Count = 0;
        int32 Step = 0;
        int32 CatalogVersion = 0, TuningRevision = 0;
        int32 Seed = 2026;
        int32 Warmup = 30;
        int32 Steps = 120;
        TArray<FTransform> Route;
        TArray<TWeakObjectPtr<UBoxComponent>> Walls;
        TArray<FWildCostStep> Samples;
        FWildCostNet Net;
        FDelegateHandle FlushHandle;
    };
}
#endif
