#pragma once
#include "CoreMinimal.h"

namespace GH::Animation
{
#if WITH_DEV_AUTOMATION_TESTS
    // 只在显式采样时记录，写日志的开销不计入姿态计算。
    struct FPoseProfile
    {
        uint64 Start = 0;
        FPoseProfile()
        {
            static const bool bEnabled = FParse::Param(FCommandLine::Get(),TEXT("GHProfilePose"));
            if (bEnabled) Start = FPlatformTime::Cycles64();
        }
        ~FPoseProfile()
        {
            if (!Start) return;
            const double Us = 1.e6 * FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - Start);
            UE_LOG(LogTemp,Display,TEXT("GHPose cost_us=%.3f"),Us);
        }
    };
#endif
}
