#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <gametools/combat/draw.hpp>
#include <gametools/math/spring.hpp>
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDrawSpringTest, "GalaxyHaven.GameTools.DrawSpring",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDrawSpringTest::RunTest(const FString&)
{
    const gametools::combat::Draw Bow{0.8, 0.4};
    TestEqual(TEXT("半程蓄力"), Bow.strength(0.4), 0.5f);
    TestEqual(TEXT("满蓄威力"), Bow.power(1.f, 20, 20), 40);
    TestEqual(TEXT("最短蓄力只给基础威力"), Bow.power(0.4f, 20, 20), 20);
    TestTrue(TEXT("非法蓄力不推进"), Bow.strength(std::numeric_limits<double>::quiet_NaN()) == 0.f);

    TestEqual(TEXT("静止伸长按临界阻尼施力"),
        gametools::math::critical_tension(10, 0, 2, 7, 1e6), 980.);
    TestEqual(TEXT("松弛不施力"), gametools::math::critical_tension(0, 5, 2, 7, 1e6), 0.);
    TestEqual(TEXT("限力截断"), gametools::math::critical_tension(300, 0, 2, 7, 1600), 1600.);
    return true;
}
#endif
