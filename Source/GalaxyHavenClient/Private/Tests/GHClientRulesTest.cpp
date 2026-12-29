#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Inventory/GHBagSlots.h"
#include "Planet/GHGunRecoil.h"
#include "Planet/GHPlanetInput.h"
#include "UI/GHUILayout.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHClientRulesTest, "GalaxyHaven.Client.Rules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGHClientRulesTest::RunTest(const FString&)
{
    using GH::Planet::GunRecoil;
    using GH::Pack::EEntry;
    const auto Rest = GunRecoil(EEntry::Rifle, 0.f);
    const auto Peak = GunRecoil(EEntry::Rifle, 0.08f);
    const auto Recovered = GunRecoil(EEntry::Rifle, 0.56f);
    TestTrue(TEXT("步枪起始无后坐"), Rest.PitchDeg == 0.f && Rest.CameraDeg == 0.f && Rest.Spread == 0.f);
    TestTrue(TEXT("步枪峰值后坐"), Peak.PitchDeg > 3.f && Peak.CameraDeg > 1.f && Peak.Spread > 4.f);
    TestTrue(TEXT("步枪回正后俯仰归零"), Recovered.PitchDeg == 0.f && Recovered.CameraDeg == 0.f);
    TestTrue(TEXT("手枪后坐大于步枪"),
        GunRecoil(EEntry::Pistol, 0.08f).PitchDeg > Peak.PitchDeg &&
        GunRecoil(EEntry::LongPistol, 0.08f).PitchDeg > GunRecoil(EEntry::Pistol, 0.08f).PitchDeg);
    TestTrue(TEXT("非枪械没有后坐"), GunRecoil(EEntry::Empty, 0.08f).PitchDeg == 0.f);

    GH::Planet::FPointerInput Pointer;
    Pointer.CancelClick();
    TestFalse(TEXT("空闲时取消单击不会产生拖动"), Pointer.IsPressed());
    Pointer.Press();
    Pointer.Move(16.);
    TestTrue(TEXT("按下并移动四像素仍可单击"), Pointer.IsPressed() && Pointer.CanClick(16.) && !Pointer.CanClick(17.));
    Pointer.Move(17.);
    Pointer.Move(0.);
    TestTrue(TEXT("拖出容差再回来仍是拖动"), Pointer.IsPressed() && Pointer.IsDragging() && !Pointer.CanClick(0.));
    Pointer.Reset();
    TestTrue(TEXT("归还捕获后清除按压和拖动"), !Pointer.IsPressed() && !Pointer.IsDragging() && !Pointer.CanClick(0.));
    Pointer.Press();
    Pointer.CancelClick();
    TestFalse(TEXT("取消的按压即使原地松开也不触发单击"), Pointer.CanClick(0.));

    TestEqual(TEXT("按较小边等比缩放"), GH::UI::FitScale({200, 100}, {100, 100}), 1.0);
    TestEqual(TEXT("高度不足时按高度缩放"), GH::UI::FitScale({200, 50}, {100, 100}), 0.5);
    TestEqual(TEXT("零尺寸按 1 处理"), GH::UI::FitScale({10, 10}, {0, 0}), 10.0);
    return true;
}
#endif
