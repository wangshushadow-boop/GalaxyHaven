#pragma once

#include "CoreMinimal.h"

namespace GH::Hit
{
    // 仅验收进程记录。日志本身的时间不计入样本，不把每个切片误报成一次命中。
    struct FSample
    {
#if WITH_DEV_AUTOMATION_TESTS
        explicit FSample(const TCHAR* InTag) : Tag(InTag)
        {
            static const bool Enabled = FParse::Param(FCommandLine::Get(), TEXT("GHHitSoak"));
            if (Enabled) Start = FPlatformTime::Seconds();
        }

        ~FSample()
        {
            if (Start > 0.)
            {
                const double Elapsed = (FPlatformTime::Seconds() - Start) * 1.e6;
                UE_LOG(LogTemp, Display, TEXT("GHHitSample frame=%llu stage=%s us=%.2f"),
                    static_cast<unsigned long long>(GFrameCounter), Tag, Elapsed);
            }
        }
    private:
        const TCHAR* Tag;
        double Start = 0.;
#else
        explicit FSample(const TCHAR*) {}
#endif
    };
}
