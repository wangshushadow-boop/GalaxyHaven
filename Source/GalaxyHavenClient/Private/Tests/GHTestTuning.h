#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"

namespace GH::TestTuning
{
    // 调参权限和操作端身份独立。只由有权限的一方提交，双方都等待专服快照。
    inline bool Ready(APlayerController& PC, FAutomationTestBase& Test, int32& Request,
        const TArray<FGHDebugChange>& Changes)
    {
        auto* Service = PC.FindComponentByClass<UGHDebugComponent>();
        if (!Service || !Service->SessionId()) return false;
        if (Service->CanWrite() && !Request)
        {
            Request = Service->Submit(Changes);
            if (!Request) Test.AddError(TEXT("未提交本场测试参数"));
            return false;
        }
        if (Request && Service->Last().Request == Request && !Service->Last().Ok())
        {
            Test.AddError(Service->Last().Detail);
            return false;
        }
        for (const auto& Change : Changes)
            if (Service->Tuning()->Get(Change.Id()) != Change.Value) return false;
        return true;
    }
}
#endif
