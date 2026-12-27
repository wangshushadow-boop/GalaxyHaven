#include "Tests/GHStockUITest.h"
#include "Building/GHBlueprintLibrary.h"
#include "Building/GHBuildPresets.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHotbarTest, "GalaxyHaven.Network.Hotbar",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHotbarTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    FHotbar Bar;
    FGHBagLayout Layout;
    TestFalse(TEXT("库存未知时禁止绑定"),Bar.BindSlot(0,FBinding::Stock(1),Layout));
    Layout.Slots.SetNum(Total);
    Bar.Initialize(Layout);
    TestFalse(TEXT("原料不能绑定施工"),Bar.BindSlot(0,FBinding{EEntry::Wood},Layout));
    TestFalse(TEXT("无效材质不得绑定"),Bar.BindSlot(0,FBinding::Stock(0),Layout));
    TestTrue(TEXT("锁定规格和自动规格可以并存"),Bar.BindSlot(8,FBinding::Stock(1,EGHShape::Rod4),Layout) &&
        Bar.Get(2)==FBinding::Stock(1));
    auto Invalid = FBinding::Stock(1,EGHShape::Rod4);
    Invalid.Spec.EndCm = 120.;
    TestFalse(TEXT("不保存下料尺寸"),Bar.BindSlot(9,Invalid,Layout));
    const auto Frame = FBinding::Preset(1,2);
    TestTrue(TEXT("门框快捷格保留所选材质"),Bar.BindSlot(7,Frame,Layout) && Bar.Get(7) == Frame);
    TestTrue(TEXT("无效预设或材质不能替换已有快捷格"),
        !Bar.BindSlot(7,FBinding::Preset(GH::Building::BuildPresets::Count,2),Layout) &&
        !Bar.BindSlot(7,FBinding::Preset(1,0),Layout) && Bar.Get(7) == Frame);
    FBinding Set;
    Set.Design = FGuid::NewGuid();
    Set.Item = EEntry::Assembly;
    Set.Revision = 1;
    Set.Digest = 123;
    const GH::Building::FBlueprintEntry Catalog[] = {{Set.Design,TEXT("测试组合"),Set.Revision,Set.Digest,{}}};
    Bar.ReloadDesigns(Catalog);
    TestTrue(TEXT("组合快捷格带身份和修订"),Bar.BindSlot(9,Set,Layout) && Bar.Get(9) == Set);
    Bar.ReloadDesigns({});
    TestTrue(TEXT("自定义构件失效不影响预设快捷格"),
        Bar.State(Bar.Get(9),Layout) == EBindingState::StaleDesign &&
        Bar.State(Bar.Get(7),Layout) == EBindingState::Ready);
    return FGHStockUITestRun::Start(*this,TEXT("Hotbar"));
}
#endif
