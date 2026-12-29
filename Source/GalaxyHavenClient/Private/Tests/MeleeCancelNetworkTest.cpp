#include "Tests/ArcheryInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Action/GHActions.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHSlateTest.h"

namespace GH::MeleeCancel
{
    enum class EStep { Meet, Camp, Ready, Press, Bag, Close, Swap, Tool, Focus, Hold, Up, Dash, Reject, Roll, Verify, Finish };

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        EStep Step = EStep::Meet;
        bool bDriver = false, bFull = false, bRoll = false;
        double Started = FPlatformTime::Seconds(), Next = 0.;
        int32 Seen = 0, LastPress = 0, Request = 0, ReplyId = 0;
        int64 Longest = 0;

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("MeleeCancel %s 操作端=%d 阶段=%d 蓄力次数=%d 编号=%d 最长=%lld 翻滚=%d"),
                Why,bDriver,int32(Step),Seen,LastPress,Longest,bRoll));
            return true;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now-Started>60.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Journal || World->GetNetMode()!=NM_Client ||
                Local->GetLocalRole()!=ROLE_AutonomousProxy) return false;
            if (Step==EStep::Meet)
            {
                const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                if (!Bag || !Bag->GetSnapshot().Revision || !View || !View->HasMouseCapture() ||
                    View->GetType()!=TEXT("SGHPlanetView") || !Local->GetCharacterMovement()->IsMovingOnGround())
                    return false;
                for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Peer->GetLocalRole()!=ROLE_SimulatedProxy || !Peer->GetPlayerState()) continue;
                    Partner = Peer;
                    bDriver = Local->GetPlayerState()->GetPlayerId()<Peer->GetPlayerState()->GetPlayerId();
                    if (!Tap(EKeys::J)) return Fail(TEXT("连接营地失败"));
                    Step = EStep::Camp;
                    break;
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("同伴离开"));
            const auto* Camp = Journal->State().Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step==EStep::Camp)
            {
                // 只有准备训练兽走营地命令。观察端按 U 通知操作端已就绪。
                if (!Tap(EKeys::J) || (bDriver ? !Journal->Send(EGHAction::Hunt) : !Tap(EKeys::U)))
                    return Fail(TEXT("准备失败"));
                Step = EStep::Ready;
                return false;
            }
            const auto* Beast = Camp->Beast.Get();
            if (!IsValid(Beast)) return false;
            auto* Fighter = bDriver ? Local : Peer;
            const auto& Moves = Fighter->Actions();
            const auto& Frame = Moves.AuthorityFrame();
            const auto ActionView = Moves.View();
            const auto Motion = ActionView.Frame.Motion;
            if (Beast->Health()!=120 || Frame.QueuedId || Frame.Motion==EGHMotion::Strike ||
                Frame.Motion==EGHMotion::Heavy || Motion==EGHMotion::Strike || Motion==EGHMotion::Heavy)
                return Fail(TEXT("取消后仍出招或造成伤害"));
            if (Motion==EGHMotion::Charge && Frame.PressId && Frame.PressId!=LastPress)
            {
                LastPress = Frame.PressId;
                ++Seen;
            }
            const auto* Movement = Fighter->GetCharacterMovement();
            bFull |= Motion==EGHMotion::Charge && Moves.ChargePercent()==100;
            bRoll |= Fighter->GetTraversal()==EGHTraversal::Roll;
            const bool bRestored = !Frame.PressId && Motion==EGHMotion::Idle && ActionView.HeldMs<0 &&
                !ActionView.bPredicted && !ActionView.bHasBuffer && Fighter->GetTraversal()==EGHTraversal::None &&
                FMath::IsNearlyEqual(Movement->GetMaxSpeed(),Movement->MaxWalkSpeed);

            if (bDriver)
            {
                const auto& Sent = Journal->LastRequest();
                const auto& Reply = Journal->Last();
                if (Sent.Action==EGHAction::ReleaseCharge || Reply.Action==EGHAction::ReleaseCharge)
                    return Fail(TEXT("失效的松键仍发出了攻击请求"));
                switch (Step)
                {
                case EStep::Ready:
                    if (Peer->HeldItem()!=EGHHeldItem::Bow || !Approach.Ready(*Local,*Beast)) return false;
                    Next = Now+.4;
                    Step = EStep::Press;
                    return false;
                case EStep::Press:
                    if (Now<Next || !bRestored) return false;
                    if (!Mouse(EKeys::LeftMouseButton,true) || Moves.HeldMs()<0 ||
                        Sent.Action!=EGHAction::Charge || Sent.Id<=Request)
                        return Fail(TEXT("左键未开始新的蓄力"));
                    Request = Sent.Id;
                    Step = Seen==0 ? EStep::Bag : Seen==1 ? EStep::Swap : Seen==2 ? EStep::Focus :
                        Seen==3 ? EStep::Hold : EStep::Dash;
                    return false;
                case EStep::Bag:
                    if (Frame.PressId!=Request || Moves.HeldMs()<500) return false;
                    if (!Tap(EKeys::Tab) || Sent.Action!=EGHAction::CancelCharge || Sent.Motion.ChargeId!=Request)
                        return Fail(TEXT("打开背包未取消原按压"));
                    ReplyId = Sent.Id;
                    Step = EStep::Close;
                    return false;
                case EStep::Close:
                    if (Reply.Id!=ReplyId) return false;
                    if (Reply.Result!=EGHResult::Success) return Fail(TEXT("服务端未接受背包取消"));
                    if (!bRestored) return false;
                    if (!Tap(EKeys::Tab)) return Fail(TEXT("关闭背包失败"));
                    Next = Now+.25;
                    Step = EStep::Up;
                    return false;
                case EStep::Swap:
                    if (Frame.PressId!=Request || Moves.HeldMs()<500) return false;
                    if (!Tap(EKeys::Seven) || Local->HeldItem()!=EGHHeldItem::Drill ||
                        Sent.Action!=EGHAction::CancelCharge || Sent.Motion.ChargeId!=Request)
                        return Fail(TEXT("切换地形工具未取消按压"));
                    Next = Now+.35;
                    Step = EStep::Tool;
                    return false;
                case EStep::Tool:
                    if (Now<Next || !bRestored) return false;
                    // 两次按住中途都改变左键用途，松键不能触发新的用途。
                    if (Local->HeldItem()!=EGHHeldItem::Drill || !Mouse(EKeys::LeftMouseButton,false) ||
                        !Mouse(EKeys::LeftMouseButton,true) || !Tap(EKeys::X) || Local->HeldItem()!=EGHHeldItem::Empty ||
                        !Mouse(EKeys::LeftMouseButton,false) || Sent.Id!=Reply.Id || Moves.HeldMs()>=0)
                        return Fail(TEXT("持键收起地形工具后松键误触发攻击"));
                    // 建造按下后直接换剑，松键仍属于原按压。
                    if (!Tap(EKeys::Three)) return Fail(TEXT("未响应建造快捷键"));
                    if (!PointerAt({.42,.45}, true)) return Fail(TEXT("建造时未收到左键按下"));
                    if (!Tap(EKeys::K) || Local->HeldItem()!=EGHHeldItem::Sword) return Fail(TEXT("建造中换剑失败"));
                    if (!Mouse(EKeys::LeftMouseButton,false)) return Fail(TEXT("换剑后未收到左键松开"));
                    if (Sent.Id!=Reply.Id || Moves.HeldMs()>=0)
                        return Fail(TEXT("建造按住左键换剑后松键误触发攻击"));
                    if (!Tap(EKeys::X) || Local->HeldItem()!=EGHHeldItem::Empty)
                        return Fail(TEXT("换剑测试后未恢复空手"));
                    Next = Now+.4;
                    Step = EStep::Press;
                    return false;
                case EStep::Focus:
                    {
                        if (Frame.PressId!=Request || Moves.HeldMs()<500) return false;
                        auto& Slate = FSlateApplication::Get();
                        const auto View = Slate.GetKeyboardFocusedWidget();
                        if (!View) return Fail(TEXT("丢失地表焦点"));
                        Slate.ClearKeyboardFocus(EFocusCause::Cleared);
                        if (Sent.Action!=EGHAction::CancelCharge || Sent.Motion.ChargeId!=Request)
                            return Fail(TEXT("失焦未取消按压"));
                        Slate.SetKeyboardFocus(View,EFocusCause::SetDirectly);
                        Next = Now+.35;
                        Step = EStep::Up;
                        return false;
                    }
                case EStep::Hold:
                    Longest = FMath::Max(Longest,Moves.HeldMs());
                    if (LastPress!=Request) return false;
                    if (Frame.PressId!=Request || Motion!=EGHMotion::Charge)
                        return Fail(TEXT("持续按住时蓄力被自动取消"));
                    if (Longest<4000) return false;
                    if (Moves.ChargePercent()!=100) return Fail(TEXT("超过四秒未保持满蓄"));
                    PoseTests::CaptureFrame(TEXT("MeleeHold"),true);
                    Step = EStep::Bag;
                    return false;
                case EStep::Up:
                    {
                        // 维持物理按压，恢复操作后再松开，确保旧按键无法重新触发。
                        // 先等取消确认与角色属性各自到达，再检查持续按住不会启动新请求。
                        if (Now<Next || Moves.IsPredicting() || Frame.PressId==Request) return false;
                        if (!bRestored || (Sent.Action==EGHAction::Charge && Sent.Id!=Request))
                            return Fail(TEXT("取消后自动重新蓄力"));
                        const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                        if (!View || View->GetType()!=TEXT("SGHPlanetView")) return false;
                        // 失焦会释放捕获。命中网格更新后在地表右击，后续松键必须由恢复环视的视口接收。
                        if (!View->HasMouseCapture() && (!PointerAt({.42,.45},true,EKeys::RightMouseButton) ||
                            !Mouse(EKeys::RightMouseButton,false) || !SlateTests::PlanetView()->IsMouseLook()))
                            return Fail(TEXT("恢复环视失败"));
                        if (!Mouse(EKeys::LeftMouseButton,false)) return Fail(TEXT("未收到失效按压的松键"));
                        Step = EStep::Press;
                        Next = Now+.35;
                        return false;
                    }
                case EStep::Dash:
                    if (Frame.PressId!=Request || Moves.HeldMs()<500) return false;
                    if (!Tap(EKeys::L) || Moves.Current()!=EGHMotion::Charge)
                        return Fail(TEXT("未学习疾步时中断了蓄力"));
                    ReplyId = Request+1;
                    Step = EStep::Reject;
                    return false;
                case EStep::Reject:
                    if (Reply.Id!=ReplyId) return false;
                    if (Reply.Action!=EGHAction::Dash || Reply.Result!=EGHResult::NotReady || Reply.Motion.PressId!=Request ||
                        Frame.PressId!=Request || Motion!=EGHMotion::Charge)
                        return Fail(TEXT("疾步拒绝未保留原按压"));
                    // 故意先抬鼠标再按 Ctrl，验证同帧闪避优先于待发的攻击。
                    if (!Mouse(EKeys::LeftMouseButton,false) || !Tap(EKeys::L) || !Tap(EKeys::LeftControl))
                        return Fail(TEXT("同帧松键翻滚输入失败"));
                    Step = EStep::Roll;
                    return false;
                case EStep::Roll:
                    if (Sent.Id!=ReplyId) return Fail(TEXT("翻滚被低优先级输入抢占或错误地发送了主动取消"));
                    if (!bRoll || !bRestored) return false;
                    Next = Now+.6;
                    Step = EStep::Verify;
                    return false;
                case EStep::Verify:
                    if (Now<Next) return false;
                    // 换剑作为双端结束信号，观察端需独立看到五次蓄力及翻滚。
                    if (!bRestored || !Tap(EKeys::K)) return Fail(TEXT("翻滚后未恢复操作"));
                    Step = EStep::Finish;
                    return false;
                case EStep::Finish: break;
                default: return Fail(TEXT("未知操作"));
                }
            }
            if (Fighter->HeldItem()!=EGHHeldItem::Sword) return false;
            if (Seen!=5 || !bFull || !bRoll || Frame.PressId || ActionView.bHasBuffer)
                return Fail(TEXT("蓄力、满蓄或翻滚同步失败"));
            UE_LOG(LogTemp,Display,TEXT("NetworkMeleeCancel OK driver=%d shots=0 charge=5 roll=1 hp=120"),bDriver);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMeleeCancelTest,"GalaxyHaven.Network.MeleeCancel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHMeleeCancelTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::MeleeCancel::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
