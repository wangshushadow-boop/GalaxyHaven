#include "Tests/GHStockUITest.h"
#include "Building/GHBlueprintLibrary.h"
#include "Building/GHBuildPresets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/AutomationCommon.h"
#include "UI/Inventory/SGHFieldPack.h"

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
    using namespace GH::SlateTests;
    FGHStockUITestRun::Start(*this,TEXT("Hotbar"));

    // 两端绑定的方材不同。离开地表时不保留控件，重新进入后核对各自的快捷格。
    const auto Saved = MakeShared<FBinding>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Saved]
    {
        if (HasAnyErrors()) return true;
        const auto View = PlanetView();
        if (!TestTrue(TEXT("地表已绑定快捷栏"), View && View->Hotbar)) return true;
        *Saved = View->Hotbar->Model().Get(7);
        TestTrue(TEXT("返回星图前收起快捷栏"), ClickButton("HotbarToggle"));
        TestTrue(TEXT("从地表返回星图"), ClickButton("LeaveHome"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (HasAnyErrors()) return true;
        TestFalse(TEXT("返回星图后地表已离开活动控件树"), PlanetView().IsValid());
        TestTrue(TEXT("打开星图背包"), ClickButton("ToggleBag"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (HasAnyErrors()) return true;
        const auto Root = FSlateApplication::Get().GetGameViewport().ToSharedRef();
        TestFalse(TEXT("星图背包独占页面"), FindWidget(Root,"SGHGalaxyCanvas").IsValid());
        const auto Pack = StaticCastSharedPtr<SFieldPack>(FindWidget(Root,"GH::Pack::SFieldPack"));
        const auto Hand = FindWidget(Root,"BagHand");
        if (!TestTrue(TEXT("星图背包有手持格"),Pack && Hand)) return true;
        const auto& Geo = Hand->GetCachedGeometry();
        TestTrue(TEXT("星图背包自行捕获拖拽"),SimulateMissedRelease("PackBow",Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f)) &&
            Pack->HasMouseCapture() && Pack->DragState().Moved());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (HasAnyErrors()) return true;
        const auto Root = FSlateApplication::Get().GetGameViewport().ToSharedRef();
        const auto Pack = StaticCastSharedPtr<SFieldPack>(FindWidget(Root,"GH::Pack::SFieldPack"));
        TestTrue(TEXT("星图漏派松键后释放捕获并取消拖拽"),Pack && !Pack->HasMouseCapture() && !Pack->DragState().Active());
        SendWalkKey(EKeys::Escape,true);
        SendWalkKey(EKeys::Escape,false);
        const auto Button = FindWidget(Root,"ToggleBag");
        TestTrue(TEXT("关闭背包后焦点回到星图按钮"), Button && Button->HasKeyboardFocus());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (!HasAnyErrors()) TestTrue(TEXT("由星图重新进入地表"), ClickButton("EnterHome"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Saved]
    {
        if (HasAnyErrors()) return true;
        const auto View = PlanetView();
        if (!View || !View->Camera.OnSurface() || !View->Hotbar) return false;
        TestTrue(TEXT("重建地表视图后保持本地快捷格绑定和收起状态"),
            View->Hotbar->Model().Get(7) == *Saved && View->Hotbar->Model().IsHidden());
        return true;
    }));
    return true;
}
#endif
