#include "Tests/GHStockUITest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHotbarTest, "GalaxyHaven.Network.Hotbar",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHotbarTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    FHotbar Bar;
    FGHBagLayout Layout;
    TestFalse(TEXT("库存未知时禁止绑定"),Bar.Bind(0,FBinding::Stock(1)));
    Layout.Slots.SetNum(Total);
    Bar.Initialize(Layout);
    TestFalse(TEXT("原料不能绑定施工"),Bar.Bind(0,EEntry::Wood));
    TestFalse(TEXT("无效材质不得绑定"),Bar.Bind(0,FBinding::Stock(0)));
    TestTrue(TEXT("锁定规格和自动规格可以并存"),Bar.Bind(8,FBinding::Stock(1,EGHShape::Rod4)) &&
        Bar.Get(2)==FBinding::Stock(1));
    auto Invalid = FBinding::Stock(1,EGHShape::Rod4);
    Invalid.Spec.EndCm = 120.;
    TestFalse(TEXT("不保存下料尺寸"),Bar.Bind(9,Invalid));
    FBinding Set;
    Set.Design = FGuid::NewGuid();
    Set.Item = EEntry::Assembly;
    Set.Revision = 1;
    Set.Digest = 123;
    TestTrue(TEXT("组合快捷格带身份和修订"),Bar.Bind(9,Set) && Bar.Get(9) == Set);
    return FGHStockUITestRun::Start(*this,TEXT("Hotbar"));
}
#endif
