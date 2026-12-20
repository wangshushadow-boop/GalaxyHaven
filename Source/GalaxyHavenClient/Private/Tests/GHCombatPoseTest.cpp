#include "Animation/GHCombatPose.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace GH::Animation
{
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCombatPoseTest, "GalaxyHaven.Animation.CombatPose",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FGHCombatPoseTest::RunTest(const FString&)
    {
        FCombatPose Pose;
        FPoseInput Input;
        Input.Delta = .01f;
        Input.Health = 100;
        FGHActionFrame Frame;
        Frame.Motion = EGHMotion::Strike;
        Frame.DurationMs = 450;
        Frame.Instance = 1;
        Frame.OriginPress = 8;
        Frame.Combo = 2;
        const auto At = [&](int64 Time, bool bPredicted = false)
        {
            Input.Action = UGHActions::Describe(Frame,Time);
            Input.Action.bPredicted = bPredicted;
            return Pose.Sample(Input,Resolve(Input),nullptr);
        };
        const auto Strike = At(100,true);
        TestTrue(TEXT("第二拳换手"), Strike.bLeft && Strike.Clip == TEXT("Strike2") && Strike.Reach > 0);
        Frame.StartedMs = 40;
        Frame.Instance = 3;
        const auto Correction = At(110);
        TestTrue(TEXT("确认同一次按压不重播"), !Pose.bNewAction && Correction.Phase >= Strike.Phase);
        ++Frame.Serial;
        Frame.QueuedId = 9;
        At(120);
        TestFalse(TEXT("入队不换招"), Pose.bNewAction);
        TestTrue(TEXT("有限时间内回到真实相位"), FMath::IsNearlyEqual(At(200).Phase,160.f/450.f));
        Frame.StartedMs += 120;
        const float Delayed = At(210).Phase;
        TestTrue(TEXT("较晚回执仍持续播放"), At(220).Phase > Delayed);
        TestEqual(TEXT("有标记时对齐接触点"), Pose.ClipTime(.3f,.3f,.6f),.6f);
        TestEqual(TEXT("无标记时线性采样"), Pose.ClipTime(.3f,.3f,-1.f),.3f);

        Frame = {};
        Frame.PressId = 9;
        Frame.PressedMs = 1000;
        const auto Raise = At(1199,true);
        const auto Charge = At(1200,false);
        TestTrue(TEXT("先预备轻拳，达到长按阈值才混入重拳"), Raise.Clip == TEXT("Strike1") &&
            Charge.Clip == TEXT("Heavy") && Charge.Weight < 1.f && Pose.bFromLast && !Pose.bNewAction);
        const auto Full = At(4500);
        const auto Hold = At(4800);
        TestTrue(TEXT("满蓄后继续呼吸，按住不出招"), Full.Motion == EGHMotion::Charge &&
            Hold.Motion == EGHMotion::Charge && Full.Phase == 1.f && Hold.Phase == 1.f &&
            !FMath::IsNearlyEqual(Full.Breath,Hold.Breath) && !Pose.bNewAction);
        Frame.PressId = 10;
        Frame.PressedMs = 5000;
        At(5100,true);
        const float Ready = Pose.WindFraction;
        Frame = {};
        Frame.OriginPress = 10;
        Frame.Motion = EGHMotion::Strike;
        Frame.Combo = 1;
        Frame.StartedMs = 5100;
        Frame.DurationMs = 450;
        At(5110,true);
        TestTrue(TEXT("短按松开从已抬起的手继续出拳"), Ready > 0.f && Pose.WindFraction == Ready);
        Frame = {};
        Frame.Motion = EGHMotion::Strike;
        Frame.Combo = 3;
        Frame.DurationMs = 450;
        const auto Third = At(100);
        TestTrue(TEXT("第三段收尾使用右拳原片"), Third.bThird && !Third.bLeft &&
            Third.Clip == TEXT("Strike1") && Third.Reach > 0);

        Frame = {};
        Frame.Motion = EGHMotion::Guard;
        Frame.DurationMs = 500;
        Frame.ParryMs = 20;
        const auto Guard = At(20);
        TestTrue(TEXT("在本次招架截止前抬臂且不出拳"), Guard.Weight == 1 && Guard.Guard == 1 && Guard.Reach == 0);
        Frame.Motion = EGHMotion::MultiHit;
        Frame.DurationMs = 410;
        Frame.First = FIntPoint(115,130);
        Frame.Second = FIntPoint(305,345);
        const auto First = At(115);
        const auto Second = At(305);
        TestTrue(TEXT("两次挥击按自定义窗口换手"), First.Reach > 0 && !First.bLeft && Second.Reach > 0 && Second.bLeft);
        Input.Base = EBase::Roll;
        TestTrue(TEXT("闪避后不继续第二击"), At(310).Reach == 0.f);
        Input.Base = EBase::Travel;
        Frame = {};
        Input.Counter.Volley = 1;
        Input.Counter.Outcome = EGHDefenseOutcome::Blocked;
        TestEqual(TEXT("未收到命中事件时不按轮次猜受击"),At(0).Reaction,0.f);
        FGHImpactPose Impact;
        Impact.Back = .25f;
        TestTrue(TEXT("确认格挡后有反馈"),Pose.Sample(Input,Resolve(Input),nullptr,Impact).Reaction > 0);
        Input.Delta = 1;
        TestEqual(TEXT("相同轮次不重播"), At(1000).Reaction,0.f);
        Input.Delta = .01f;
        Input.Health = 80;
        TestEqual(TEXT("单独复制血条不重复播放受击"),At(1010).Reaction,0.f);
        ++Input.Action.Life;
        TestEqual(TEXT("换代清掉旧冲击"), Pose.Sample(Input,Resolve(Input),nullptr).Reaction,0.f);
        Frame = {};
        Frame.Motion = EGHMotion::Strike;
        Frame.Combo = 1;
        Frame.Instance = 9;
        Frame.DurationMs = 450;
        Frame.BeginMs = 90;
        Frame.EndMs = 145;
        TestTrue(TEXT("权威窗口对齐峰值"),FMath::IsNearlyEqual(At(90).Reach,1.f));
        Impact.Sequence = 1;
        Impact.StopMs = 50;
        const auto Freeze = [&](int64 Time)
        {
            Input.Action = UGHActions::Describe(Frame,Time);
            return Pose.Sample(Input,Resolve(Input),nullptr,Impact).Phase;
        };
        const float Stopped = Freeze(110);
        TestEqual(TEXT("命中暂停整套近战动作"),Freeze(150),Stopped);
        TestTrue(TEXT("停顿结束单调追赶"),Freeze(180)>Stopped && Freeze(449)>.99f);
        ++Frame.Instance;
        Frame.Combo = 2;
        TestTrue(TEXT("接段不继承停顿"),FMath::IsNearlyEqual(At(15).Phase,15.f/450.f));

        Input.Item = EGHHeldItem::Sword;
        Frame = {};
        Frame.PressId = 20;
        Frame.PressedMs = 1000;
        const auto StartHold = At(1199);
        const auto SwordHold = At(1200);
        TestTrue(TEXT("持剑越过长按门槛不切片"), StartHold.Clip == TEXT("SwordCharge") &&
            SwordHold.Clip == StartHold.Clip && !Pose.bNewBlend);
        Input.Action = UGHActions::Describe(Frame,1500);
        constexpr uint8 HoldSteps[] = {2,3,4,1};
        for (uint8 Step : HoldSteps)
        {
            Input.Action.Frame.Combo = Step;
            const auto Stance = Pose.Sample(Input,Resolve(Input),nullptr);
            TestTrue(TEXT("换段和过窗不重启持剑蓄力"), Stance.Clip == StartHold.Clip &&
                Stance.Step == 0 && !Pose.bNewBlend && Stance.Coil == 1.f);
        }
        Frame = {};
        Frame.Motion = EGHMotion::Heavy;
        Frame.bSword = true;
        Frame.Combo = 4;
        Frame.OriginPress = 20;
        Frame.StartedMs = 1500;
        Frame.DurationMs = 600;
        const auto Cut = At(1510);
        TestTrue(TEXT("松手从蓄力接回对应刀数"), Cut.Motion == EGHMotion::Heavy &&
            Cut.Step == 4 && Pose.bFromLast && Cut.Weight < 1.f);
        return true;
    }
}
#endif
