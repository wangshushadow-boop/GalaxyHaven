#include "Tests/ArcheryInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Action/GHActions.h"
#include "Animation/GHPoseTypes.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/SkeletalMeshComponent.h"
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

namespace GH::MeleeInput
{
    enum class EStep { Meet, Camp, Ready, First, Second, Queued, Third, Hold, Strafe, Stop, Release, Finish };

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        EStep Step = EStep::Meet;
        bool bDriver = false, bQueued = false, bFull = false, bHeavy = false;
        double Started = FPlatformTime::Seconds(), Next = 0.;
        int32 Hp = 120, Seen = 0, LastCombo = 0, Origin = 0, Second = 0;
        TOptional<FVector> HoldAt;
        double PeakSpeed = 0., Distance = 0.;

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("MeleeInput %s 操作端=%d 阶段=%d hp=%d 段数=%d 缓存=%d 满蓄=%d 重击=%d"),
                Why,bDriver,int32(Step),Hp,LastCombo,bQueued,bFull,bHeavy));
            return true;
        }

        // 只从 Slate 发送键鼠操作。按下必须立即预测，松手不能借助脚本补请求。
        static bool Press(const UGHActions& Moves, const UGHJourney& Journal, bool bTap)
        {
            const int32 Before = Journal.LastRequest().Id;
            if (!ArcheryInput::Mouse(EKeys::LeftMouseButton,true) || Moves.HeldMs()<0 ||
                Journal.LastRequest().Action!=EGHAction::Charge || Journal.LastRequest().Id<=Before) return false;
            return !bTap || ArcheryInput::Mouse(EKeys::LeftMouseButton,false);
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
            if (Fighter->HeldItem()!=EGHHeldItem::Empty) return Fail(TEXT("操作端未保持空手"));

            // 生命与角色通过不同通道复制，各自验证顺序，不假设同帧到达。
            if (Hp!=Beast->Health())
            {
                constexpr int32 Sequence[]{100,75,40,0};
                if (Seen>=4 || Beast->Health()!=Sequence[Seen]) return Fail(TEXT("三段或重击伤害错误"));
                Hp = Beast->Health();
                ++Seen;
                UE_LOG(LogTemp,Display,TEXT("MeleeInput driver=%d hit=%d hp=%d"),bDriver,Seen,Hp);
            }
            if (Frame.Motion==EGHMotion::Strike && Frame.Combo!=LastCombo)
            {
                if (Frame.Combo!=LastCombo+1 || Frame.OriginPress<=Origin || Frame.Combo>3)
                    return Fail(TEXT("权威连段或按压编号错误"));
                LastCombo = Frame.Combo;
                Origin = Frame.OriginPress;
            }
            if (ActionView.Frame.Motion==EGHMotion::Charge)
            {
                if (!HoldAt.IsSet()) HoldAt = Fighter->GetActorLocation();
                Distance = FMath::Max(Distance,FVector::Dist(HoldAt.GetValue(),Fighter->GetActorLocation()));
                // 操作端取预测速度，旁观端取收到的服务端速度。排除坡面竖向分量和本地平滑校正。
                const FVector Velocity = bDriver ? Fighter->GetVelocity() : Fighter->GetReplicatedMovement().LinearVelocity;
                const FVector Tangent = FVector::VectorPlaneProject(Velocity,Fighter->GetActorUpVector());
                PeakSpeed = FMath::Max(PeakSpeed,Tangent.Size());
            }
            if (!bFull && ActionView.Frame.Motion==EGHMotion::Charge && Moves.ChargePercent()==100)
            {
                bFull = true;
                PoseTests::CaptureFrame(TEXT("MeleeFull"),true);
            }
            bHeavy |= Frame.Motion==EGHMotion::Heavy && Frame.OriginPress>Origin && !Frame.Combo;

            if (bDriver)
            {
                const auto& Reply = Journal->Last();
                bQueued |= Second && Reply.Action==EGHAction::ReleaseCharge &&
                    Reply.Result==EGHResult::Success && Reply.Motion.QueuedId==Second;
                switch (Step)
                {
                case EStep::Ready:
                    if (Peer->HeldItem()!=EGHHeldItem::Bow || !Approach.Ready(*Local,*Beast)) return false;
                    Step = EStep::First;
                    Next = Now+.4;
                    return false;
                case EStep::First:
                    if (Now<Next) return false;
                    if (!Press(Moves,*Journal,true)) return Fail(TEXT("首次轻点未进入抬手"));
                    // 在第一段的缓存区间内轻点。是否真正排队以专服回执为准。
                    Next = Now+.16;
                    Step = EStep::Second;
                    return false;
                case EStep::Second:
                    if (Now<Next) return false;
                    if (!Press(Moves,*Journal,true)) return Fail(TEXT("第二次轻点失败"));
                    Second = Journal->LastRequest().Id;
                    Step = EStep::Queued;
                    return false;
                case EStep::Queued:
                    if (LastCombo!=2) return false;
                    if (!bQueued || Frame.OriginPress!=Second) return Fail(TEXT("提前轻点未按原编号执行"));
                    Step = EStep::Third;
                    return false;
                case EStep::Third:
                    // 以第二击的权威起点安排下一次按压，血量复制另行校验。
                    if (ActionView.AgeMs < Frame.ComboOpenMs-100) return false;
                    if (!Press(Moves,*Journal,true)) return Fail(TEXT("第三次轻点失败"));
                    Step = EStep::Hold;
                    return false;
                case EStep::Hold:
                    if (LastCombo!=3 || ActionView.AgeMs < Frame.EndMs) return false;
                    if (ActionView.Frame.Motion!=EGHMotion::Strike || !Press(Moves,*Journal,false) ||
                        Moves.View().ActiveCombo()!=3) return Fail(TEXT("收招中按住覆盖了第三击"));
                    Step = EStep::Strafe;
                    return false;
                case EStep::Strafe:
                    // 真实按下方向与冲刺键，检查移动结果，不能只看速度上限的返回值。
                    if (!HoldAt.IsSet()) return false;
                    if (!Key(EKeys::LeftShift,true) || !Key(EKeys::D,true))
                        return Fail(TEXT("侧移输入未被接收"));
                    Next = Now+.45;
                    Step = EStep::Stop;
                    return false;
                case EStep::Stop:
                    if (Now<Next) return false;
                    Key(EKeys::D,false);
                    Key(EKeys::LeftShift,false);
                    Step = EStep::Release;
                    return false;
                case EStep::Release:
                    {
                        // 侧移已改变目标方位，仍保持左键按下，通过鼠标转向并补走到攻击距离。
                        if (!Approach.Ready(*Local,*Beast) || !bFull ||
                            Moves.HeldMs()<Moves.ChargeTiming().FullMs+180) return false;
                        auto* Movement = Local->GetCharacterMovement();
                        if (!FMath::IsNearlyEqual(Movement->GetMaxSpeed(),Movement->MaxWalkSpeed*.5f))
                            return Fail(TEXT("蓄力未限制移动速度"));
                        if (!Mouse(EKeys::LeftMouseButton,false)) return Fail(TEXT("满蓄松开失败"));
                        Step = EStep::Finish;
                        return false;
                    }
                case EStep::Finish:
                    if (ActionView.bPredicted || ActionView.HeldMs>=0 || ActionView.bHasBuffer) return false;
                    break;
                default: return Fail(TEXT("未知操作"));
                }
            }
            if (Hp || !bHeavy) return false;
            if (!bFull || LastCombo!=3 || !FMath::IsNearlyEqual(Fighter->GetCharacterMovement()->GetMaxSpeed(),
                Fighter->GetCharacterMovement()->MaxWalkSpeed)) return Fail(TEXT("满蓄姿态、段数或移速恢复错误"));
            const double Cap = Fighter->GetCharacterMovement()->MaxWalkSpeed*.5;
            UE_LOG(LogTemp,Display,TEXT("MeleeInput driver=%d strafe=%.1f speed=%.1f cap=%.1f"),bDriver,Distance,PeakSpeed,Cap);
            // 旁观端速度来自量化复制，允许 1 厘米/秒误差。
            if (Distance<20. || PeakSpeed<Cap*.8 || PeakSpeed>Cap+1.)
                return Fail(TEXT("蓄力侧移未同步或冲刺突破限速"));
            UE_LOG(LogTemp,Display,TEXT("NetworkMeleeInput OK driver=%d combo=123 hp=0 full=1 queued=%d"),bDriver,bQueued);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMeleeInputTest,"GalaxyHaven.Network.MeleeInput",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHMeleeInputTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::MeleeInput::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAirComboTest, "GalaxyHaven.Network.AirCombo",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHAirComboTest::RunTest(const FString&)
{
    struct FRun
    {
        GH::PoseTests::FReadyPair Pair;
        double Start = FPlatformTime::Seconds();
        int32 Sent = 0;
        int32 LocalCombo = 0, RemoteCombo = 0;
        int32 HeavySent = 0, HeavyCombo = 0;
        uint32 Clips = 0, Captured = 0;
        bool bHolding = false;
        FDelegateHandle Subscription;
        TWeakObjectPtr<USkeletalMeshComponent> SwordMesh;
        EVisibilityBasedAnimTickOption Visibility{};

        ~FRun()
        {
            GH::Animation::OnPose().Remove(Subscription);
            if (SwordMesh.IsValid()) SwordMesh->VisibilityBasedAnimTickOption = Visibility;
        }
        void Capture(const AActor&, const GH::Animation::FPoseInput& Input, const GH::Animation::FPoseTrace& Trace)
        {
            const auto& Frame = Input.Action.Frame;
            if (!Trace.bSwordSequence || Frame.Combo < 1 || Frame.Combo > 4 || Trace.Weight <= 0.f) return;
            const bool bHeavy = Frame.Motion == EGHMotion::Heavy;
            if (!bHeavy && Frame.Motion != EGHMotion::Strike) return;
            if (Trace.Clip != (bHeavy ? TEXT("SwordHeavy") : TEXT("SwordRegular"))) return;
            const uint32 Bit = 1u << ((bHeavy ? 4 : 0)+Frame.Combo-1);
            Clips |= Bit;
            if (!(Captured & Bit) && Trace.Phase*Frame.DurationMs >= Frame.BeginMs+25)
            {
                Captured |= Bit;
                GH::PoseTests::CaptureFrame(*FString::Printf(TEXT("Sword%s%d"),bHeavy ? TEXT("Heavy") : TEXT("Light"),
                    Frame.Combo),true);
            }
        }
    };
    const auto Run = MakeShared<FRun>();
    Run->Subscription = GH::Animation::OnPose().AddRaw(&Run.Get(),&FRun::Capture);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run,this]
    {
        if (FPlatformTime::Seconds() - Run->Start > 45.)
        {
            AddError(FString::Printf(TEXT("空挥同步超时，本机 %d 对方 %d 重击 %d/%d 动作 %02x"),
                Run->LocalCombo,Run->RemoteCombo,Run->HeavyCombo,Run->HeavySent,Run->Clips));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
        if (!Local || !Local->GetPlayerState() || !Journal || !Bag || !Bag->GetSnapshot().Revision ||
            !View || !View->HasMouseCapture() || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
        {
            if (Peer->GetLocalRole() != ROLE_SimulatedProxy || !Peer->GetPlayerState()) continue;
            const bool Sword = Local->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
            if (!Run->SwordMesh.IsValid())
            {
                Run->SwordMesh = (Sword ? Local : Peer)->GetMesh();
                Run->Visibility = Run->SwordMesh->VisibilityBasedAnimTickOption;
                Run->SwordMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            }
            if (!Run->Pair.Ready(*Local, *Peer, Sword)) return false;
            if (Sword && Local->HeldItem() != EGHHeldItem::Sword)
            {
                // 等对方已观察到空手并收起钻机，避免同帧换剑合并掉握手所需的空手状态。
                if (Peer->HeldItem() != EGHHeldItem::Empty) return false;
                GH::ArcheryInput::Tap(EKeys::K);
                return false;
            }
            if (!Sword && Peer->HeldItem() != EGHHeldItem::Sword) return false;
            // 两人都不连接营地。分别检查自己与对方收到的专服出招，排除仅本地播放。
            const auto Check = [](const UGHActions& Moves, int32& Last, bool WithSword)
            {
                const auto& Frame = Moves.AuthorityFrame();
                if (Frame.Motion != EGHMotion::Strike || Frame.Combo == Last) return true;
                if (Frame.Combo != Last + 1 || Frame.bSword != WithSword || !Frame.OriginPress) return false;
                Last = Frame.Combo;
                return true;
            };
            const auto& Moves = Local->Actions();
            if (!TestTrue(TEXT("空挥双方按顺序出招"), Check(Moves, Run->LocalCombo, Sword) &&
                Check(Peer->Actions(), Run->RemoteCombo, !Sword))) return true;
            if (Run->Sent < GH::Melee::LightSteps(Sword) && Run->LocalCombo == Run->Sent &&
                (!Run->Sent || Moves.View().AgeMs >= Moves.AuthorityFrame().ComboOpenMs - 100))
            {
                if (!TestTrue(TEXT("无目标左键轻点"), GH::MeleeInput::FRun::Press(Moves, *Journal, true) &&
                    !Journal->LastRequest().Motion.Encounter && !Journal->LastRequest().Motion.TrainingTarget &&
                    !Journal->LastRequest().Motion.WildTarget)) return true;
                ++Run->Sent;
            }
            const auto& Blade = Sword ? Moves : Peer->Actions();
            const auto& Frame = Blade.AuthorityFrame();
            if (Frame.Motion == EGHMotion::Heavy && Frame.Combo != Run->HeavyCombo)
            {
                if (!TestTrue(TEXT("每次松开长按只推进一刀"), Frame.bSword && Frame.OriginPress &&
                    Frame.Combo == Run->HeavyCombo+1 && Frame.Tier > 0)) return true;
                Run->HeavyCombo = Frame.Combo;
            }
            if (Run->LocalCombo != GH::Melee::LightSteps(Sword) || Run->RemoteCombo != GH::Melee::LightSteps(!Sword))
                return false;
            if (Sword && Run->bHolding)
            {
                // 每一刀都在接招窗口内松手，跨窗重置由固定时钟用例覆盖。
                if (Moves.HeldMs() < 310) return false;
                if (!TestTrue(TEXT("松开长按"),GH::ArcheryInput::Mouse(EKeys::LeftMouseButton,false))) return true;
                ++Run->HeavySent;
                Run->bHolding = false;
            }
            else if (Sword && Run->HeavySent < 4 && Run->HeavySent == Run->HeavyCombo &&
                (Run->HeavySent ? Moves.View().AgeMs >= 200 : Moves.Current() == EGHMotion::Idle))
            {
                if (!TestTrue(TEXT("无目标按住左键"),GH::MeleeInput::FRun::Press(Moves,*Journal,false))) return true;
                Run->bHolding = true;
            }
            if (Run->HeavyCombo != 4 || Moves.IsPredicting() || Run->Clips != 0xff ||
                Blade.View().AgeMs < Frame.EndMs) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkAirCombo OK sword=%d unarmed=123 light=1234 heavy=1234 clips=%02x"), Sword,Run->Clips);
            return true;
        }
        return false;
    }));
    return true;
}
#endif
