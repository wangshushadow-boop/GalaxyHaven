#include "Planet/GHAntiGravity.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGravityCellTest, "GalaxyHaven.Planet.GravityCell",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGravityCellTest::RunTest(const FString&)
{
    using Mode = EGHGravityMode;
    FGHGravityCell Cell;
    Cell.Set(Mode::Powered, 100.);
    Cell.Set(Mode::Powered, 102.);
    TestTrue(TEXT("重复启动不重置续航，移动重放只读电量"), Cell.Flight == 1 &&
        Cell.Seconds(103.) == 5. && Cell.Seconds(103.) == 5. && Cell.Seconds(99.) == 8.);
    Cell.Set(Mode::Idle, 103.);
    TestEqual(TEXT("关闭后在空中不充电"), Cell.Seconds(112.), 5.);
    Cell.Set(Mode::Charging, 112.);
    Cell.Set(Mode::Idle, 114.);
    TestEqual(TEXT("接地两秒补回一秒，腾空后保留"), Cell.Seconds(120.), 6.);
    Cell.Set(Mode::Powered, 120.);
    TestTrue(TEXT("新一轮只使用剩余电量，延迟结算不透支"),
        Cell.Flight == 2 && Cell.Seconds(125.) == 1. && Cell.Seconds(180.) == 0.);
    Cell.Set(Mode::Charging, 180.);
    TestEqual(TEXT("充满不溢出"), Cell.Seconds(210.), FGHGravityCell::Capacity);
    return true;
}
#endif
