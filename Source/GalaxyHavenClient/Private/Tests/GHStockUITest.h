#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHSlateTest.h"
#include "UI/Inventory/SGHHotbar.h"
#include "Misc/AutomationTest.h"

// 共享真实的 Slate 事件、场景命中与双端库存核对。每个用例独立启动和计时。
struct FGHStockUITestRun
{
    static bool Start(FAutomationTestBase& Test,const TCHAR* Scenario);
    bool Tick(FAutomationTestBase& Test);
    FString Case, Frames;
    double Begin = FPlatformTime::Seconds(), Next = 0.;
    int32 Step = 0, Player = 1, Paid = 0, Revision = 0, StockBefore = 0, Qty = 0, Existing = 0;
    FVector2D A = FVector2D::ZeroVector, B = FVector2D::ZeroVector;
};
#endif
