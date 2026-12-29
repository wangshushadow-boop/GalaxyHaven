#include "Animation/GHPoseTypes.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPoseResolverTest, "GalaxyHaven.Animation.Resolver",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGHPoseResolverTest::RunTest(const FString&)
{
    using namespace GH::Animation;
    constexpr GH::Melee::EStage Stages[] = {
        GH::Melee::EStage::Tap, GH::Melee::EStage::Light, GH::Melee::EStage::Heavy,
        GH::Melee::EStage::Full, GH::Melee::EStage::Full};
    const FGHChargeTiming Timing;
    int32 Index = 0;
    for (const int32 Boundary : {199,599,1199,3499})
    {
        TestTrue(TEXT("蓄力左侧"), Timing.Stage(Boundary) == Stages[Index]);
        TestTrue(TEXT("蓄力右侧"), Timing.Stage(Boundary+1) == Stages[Index+1]);
        ++Index;
    }
    FPoseInput Input;
    Input.bCarrying = true;
    TestTrue(TEXT("搬运"), Resolve(Input).Upper == EUpper::Carry);
    Input.Gesture = EGHWorkGesture::Place;
    TestTrue(TEXT("放置覆盖搬运"), Resolve(Input).Upper == EUpper::Gesture);
    Input.bUsing = true;
    Input.Item = EGHHeldItem::Drill;
    TestTrue(TEXT("钻机作业优先"), Resolve(Input).Upper == EUpper::Tool);
    FGHActionFrame Frame;
    Frame.Motion = EGHMotion::Strike;
    Frame.Combo = 2;
    Frame.Instance = 1;
    Frame.StartedMs = 20;
    Frame.DurationMs = 450;
    for (const int32 Age : {299,300,449,450,579,580})
    {
        const auto View = UGHActions::Describe(Frame,Frame.StartedMs+Age);
        TestTrue(TEXT("收招与接续窗口相互独立"),
            (View.Frame.Motion == EGHMotion::Strike) == (Age < 450) &&
            (View.AgeMs >= View.Frame.ComboOpenMs && View.AgeMs < View.Frame.ComboCloseMs) == (Age >= 300 && Age < 580));
    }
    Frame.PressId = 7;
    Frame.PressedMs = 260;
    Frame.Serial = 2;
    Input.Action = UGHActions::Describe(Frame,469);
    TestTrue(TEXT("续按保留上招"), Input.Action.Frame.Instance == 1 && Input.Action.Frame.Combo == 2 &&
        Input.Action.Frame.Motion == EGHMotion::Strike && Resolve(Input).Upper == EUpper::Combat);
    Input.Action = UGHActions::Describe(Frame,470);
    TestTrue(TEXT("收招衔接原按压"), Input.Action.HeldMs == 210 && Input.Action.Frame.OriginPress == 7 &&
        Input.Action.Frame.Motion == EGHMotion::Charge);
    Input.Action.Frame.Motion = EGHMotion::Guard;
    TestTrue(TEXT("防御独占"), !Resolve(Input).bEquipment);
    Input.Base = EBase::Mounted;
    TestTrue(TEXT("骑乘不出拳"), Resolve(Input).Upper == EUpper::Free);
    Input.Item = EGHHeldItem::Bow;
    TestTrue(TEXT("骑射保持座位和上身持弓"), Resolve(Input).Base == EBase::Mounted &&
        Resolve(Input).Upper == EUpper::Tool && Resolve(Input).bEquipment);
    Input.Base = EBase::Climb;
    const auto Climb = Resolve(Input);
    TestTrue(TEXT("攀爬独占四肢，不叠加持弓、格挡和作业"), Climb.Base == EBase::Climb &&
        Climb.Upper == EUpper::Free && !Climb.bEquipment);
    Input.Base = EBase::Down;
    TestTrue(TEXT("倒地清手"), Resolve(Input).Upper == EUpper::Free);
    Input = {};
    TestTrue(TEXT("拒绝与重置"), Resolve(Input).Upper == EUpper::Free);
    return true;
}
#endif
