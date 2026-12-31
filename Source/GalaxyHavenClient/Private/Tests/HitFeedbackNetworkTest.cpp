#include "Tests/GHMeleeApproach.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Action/GHActions.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "Misc/FileHelper.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreDelegates.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHCombatTargetProbe.h"
#include "GameFramework/GameStateBase.h"

namespace GH::HitFeedbackTests
{
    enum class EStep { Meet, Camp, Ready, Equip, Approach, Result, Return, Observe, Verify, Soak };

    // 两人轮流在相同距离挥拳和挥剑，然后退开挥空，再贴近向前走着出拳。
    struct FStrike { double Distance; bool Sword; bool Hit; };
    constexpr FStrike Route[]{{200.,false,false}, {200.,true,true}, {300.,true,false}, {135.,false,true}};

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        EStep Step = EStep::Meet;
        TWeakObjectPtr<AGHPlanetCharacter> Player, Peer;
        TWeakObjectPtr<AGHTrainingBeast> Target;
        FDelegateHandle Subscription;
        TArray<FGHImpactEvent> Own, Remote;
        MeleeTests::FApproach Approach;
        double Started = FPlatformTime::Seconds(), Next = 0., StopAt = 0.;
        int32 Index = 0, Press = 0, Previous = 0, Shakes = 0;
        bool bFirst = false, bWalked = false;
        const bool bSoak = FParse::Param(FCommandLine::Get(),TEXT("GHHitSoak"));
        FDelegateHandle FrameHandle;
        FGHImpactStats Before;
        FAudioDeviceHandle Mixer;
        FString WavePath;

        // 截帧验收只取游戏自身的混音，离屏渲染不依赖系统音量或窗口焦点。
        bool SaveMix()
        {
            if (!Mixer.IsValid()) return WavePath.IsEmpty();
            float Channels = 0.f, Rate = 0.f;
            const auto& Samples = Mixer->StopRecording(nullptr,Channels,Rate);
            if (Samples.IsEmpty() || Channels<1 || Rate<1) return false;
            TArray<int16> PCM;
            PCM.Reserve(Samples.Num());
            int32 Peak = 0;
            for (const float Sample : Samples)
            {
                const int32 Value = FMath::RoundToInt(FMath::Clamp(Sample,-1.f,1.f)*32767.f);
                Peak = FMath::Max(Peak,FMath::Abs(Value));
                PCM.Add(int16(Value));
            }
            TArray<uint8> Wav;
            SerializeWaveFile(Wav,reinterpret_cast<const uint8*>(PCM.GetData()),PCM.Num()*sizeof(int16),
                int32(Channels),int32(Rate));
            UE_LOG(LogTemp,Display,TEXT("HitMix channels=%.0f hz=%.0f seconds=%.2f peak=%d"),
                Channels,Rate,Samples.Num()/(Rate*Channels),Peak);
            return Peak>0 && FFileHelper::SaveArrayToFile(Wav,*WavePath);
        }
        TArray<double> Durations;
        int32 Taps = 0;
        double SampleStart = 0., LastFrame = 0.;
        double PositionSince = 0., ReportAt = 0.;

        ~FRun()
        {
            if (FrameHandle.IsValid()) FCoreDelegates::OnEndFrame.Remove(FrameHandle);
            if (Subscription.IsValid()) UGHActions::Impact.Remove(Subscription);
            if (StopAt && FSlateApplication::IsInitialized()) ArcheryInput::Key(EKeys::W,false);
        }

        void Receive(AGHPlanetCharacter& Pawn, const FGHImpactEvent& Event)
        {
            if (Event.Source!=EGHImpactSource::Melee || (&Pawn!=Player.Get() && &Pawn!=Peer.Get())) return;
            const bool bOwn = &Pawn==Player.Get();
            (bOwn ? Own : Remote).Add(Event);
            UE_LOG(LogTemp,Display,TEXT("HitFeedback first=%d own=%d seq=%lld press=%d instance=%d ms=%lld sword=%d applied=%d reason=%d distance=%.1f height=%.1f angle=%.1f ping_ms=%.1f"),
                bFirst,bOwn,Event.EventSeq,Event.OriginPress,Event.Instance,Event.ServerMs,Event.bSword,
                Event.Applied,int32(Event.Reason),Event.DistanceCm,Event.HeightCm,Event.AngleDeg,
                Player.IsValid() && Player->GetPlayerState() ? Player->GetPlayerState()->GetPingInMilliseconds() : -1.f);
        }

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("HitFeedback %s 甲=%d 步骤=%d 出手=%d 按压=%d 事件=%d/%d 距离=%.1f 偏角=%.3f 兽生命=%d 玩家生命=%d 反击=%d"),
                Reason,bFirst,int32(Step),Index,Press,Own.Num(),Remote.Num(),Approach.Distance,Approach.Yaw,
                Target.IsValid() ? Target->Health() : -1,Player.IsValid() ? Player->Health() : -1,
                Target.IsValid() ? Target->Counterattacks() : -1));
            return true;
        }

        void FrameEnd()
        {
            const double Now = FPlatformTime::Seconds();
            if (LastFrame>0.) Durations.Add((Now-LastFrame)*1000.);
            LastFrame = Now;
        }

        bool Soak(AGHPlanetCharacter& Local, const AGHTrainingBeast& Beast, const FGHImpactStats& Counts,
            double Now)
        {
            using namespace ArcheryInput;
            if (!FrameHandle.IsValid())
            {
                // 先等另一端完成四击断言。压测只读表现路由计数，避免每次出招写日志。
                UGHActions::Impact.Remove(Subscription);
                Subscription.Reset();
                Before = Counts;
                Durations.Reserve(9000);
                SampleStart = Now;
                Next = Now+1.;
                FrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this,&FRun::FrameEnd);
            }
            if (Now-SampleStart>=60.)
            {
                FCoreDelegates::OnEndFrame.Remove(FrameHandle);
                FrameHandle.Reset();
                Approach.Stop();
                if (Durations.Num()<2) return Fail(TEXT("未采到有效帧间隔"));
                Durations.Sort();
                const int32 N = Durations.Num();
                const double Span = Now-SampleStart;
                const int32 Hits = Counts.Hits-Before.Hits;
                const int32 LocalHits = Counts.LocalHits-Before.LocalHits;
                const int32 Miss = Counts.Misses-Before.Misses;
                const int32 Sounds = Counts.Sounds-Before.Sounds;
                const bool bAudio = !FParse::Param(FCommandLine::Get(),TEXT("nosound")) &&
                    Local.GetWorld()->AllowAudioPlayback();
                if (Taps<15 || Hits<8 || LocalHits<2 || Miss<2 || Counts.Duplicates!=Before.Duplicates ||
                    (bAudio && !Sounds))
                    return Fail(*FString::Printf(TEXT("持续实战采样不足 挥击=%d 命中=%d 本机=%d 挥空=%d 发声=%d 重复=%d"),
                        Taps,Hits,LocalHits,Miss,Sounds,Counts.Duplicates-Before.Duplicates));
                UE_LOG(LogTemp,Display,TEXT("NetworkHitSoak OK first=%d seconds=%.2f frames=%d fps=%.2f p50_ms=%.3f p95_ms=%.3f taps=%d hits=%d local=%d miss=%d shakes=%d sounds=%d hp=%d life=%d audio=%d peak_ms=%.3f bursts=%d reactions=%d numbers=%d"),
                    bFirst,Span,N,N/Span,Durations[(N-1)/2],Durations[(N-1)*95/100],Taps,Hits,LocalHits,Miss,
                    Counts.Shakes-Before.Shakes,Sounds,Local.Health(),Local.Actions().Life(),bAudio,Durations.Last(),
                    Counts.Bursts-Before.Bursts,Counts.Reactions-Before.Reactions,Counts.Numbers-Before.Numbers);
                return true;
            }

            // 每次训练兽重生换手。一个人在身前打实击，另一个人远处挥空。倒地期间转场并用剑练习。
            if (!Local.Health() || !Local.GetCharacterMovement()->IsMovingOnGround())
            {
                Approach.Stop();
                return false;
            }
            if (Now<Next || Local.Actions().Current()!=EGHMotion::Idle || Local.Actions().IsPredicting()) return false;
            const int32 Round = Beast.Encounter() + (Beast.Health() ? 0 : 1);
            const bool bClose = bFirst == (Round%2==0);
            if (!Approach.Ready(Local,Beast,bClose ? 125. : 350.,20.,bFirst ? -14. : 14.)) return false;
            const bool bSword = !Beast.Health() || Round%3!=0;
            if (Local.HeldItem()!=(bSword ? EGHHeldItem::Sword : EGHHeldItem::Empty))
            {
                if (!Tap(bSword ? EKeys::K : EKeys::X)) return Fail(TEXT("持续实战切换装备失败"));
                Next = Now+.35;
                return false;
            }
            if (!Mouse(EKeys::LeftMouseButton,true) || !Mouse(EKeys::LeftMouseButton,false))
                return Fail(TEXT("持续实战轻点失败"));
            ++Taps;
            Next = Now+.70;
            return false;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now-Started > (bSoak ? 150. : 75.)) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Router = World ? World->GetSubsystem<UGHImpactRouter>() : nullptr;
            if (!Local || !Journal || !Local->GetPlayerState() || !Router || World->GetNetMode()!=NM_Client) return false;
            const auto& Counts = Router->Stats();

            if (Step==EStep::Meet)
            {
                const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                if (!Bag || !Bag->GetSnapshot().Revision || !View || !View->HasMouseCapture() ||
                    View->GetType()!=TEXT("SGHPlanetView") || !Local->GetCharacterMovement()->IsMovingOnGround())
                    return false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole()!=ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    Peer = Other;
                    Player = Local;
                    bFirst = Local->GetPlayerState()->GetPlayerId()<Other->GetPlayerState()->GetPlayerId();
                    if (FParse::Value(FCommandLine::Get(),TEXT("GHHitMix="),WavePath))
                    {
                        Mixer = World->GetAudioDevice();
                        if (!Mixer.IsValid()) return Fail(TEXT("未创建音频设备"));
                        Mixer->StartRecording(nullptr,20.f);
                    }
                    Subscription = UGHActions::Impact.AddRaw(this,&FRun::Receive);
                    if (!Tap(EKeys::J)) return Fail(TEXT("打开营地失败"));
                    Step = EStep::Camp;
                    break;
                }
                return false;
            }
            if (!Peer.IsValid() || Player.Get()!=Local) return Fail(TEXT("参与者失效"));
            const auto* Camp = Journal->State().Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step==EStep::Camp)
            {
                // 用实际装备复制握手，确保两端都已订阅，再开始攻击。
                if (!Tap(EKeys::J) || (bFirst ? !Journal->Send(EGHAction::Hunt) : !Tap(EKeys::U)))
                    return Fail(TEXT("召唤或观察端就绪失败"));
                if (bSoak) Next = Now+10.;
                Step = EStep::Ready;
                return false;
            }
            auto* Beast = Camp->Beast.Get();
            if (!IsValid(Beast)) return false;
            if (Step==EStep::Soak) return Soak(*Local,*Beast,Counts,Now);
            if (Step==EStep::Ready)
            {
                if (bFirst && Peer->HeldItem()!=EGHHeldItem::Bow) return false;
                Target = Beast;
                Step = bFirst ? EStep::Equip : EStep::Observe;
            }
            if (Beast!=Target.Get() || Beast->Encounter()!=1) return Fail(TEXT("训练兽被替换或提前刷新"));
            if (Own.Num()>4 || Remote.Num()>2) return Fail(TEXT("命中重复或挥空泄漏给旁观者"));
            if (StopAt)
            {
                bWalked |= Local->GetVelocity().Size()>20.;
                if (Now >= StopAt)
                {
                    Key(EKeys::W,false);
                    StopAt = 0.;
                }
            }
            if (Now<Next) return false;
            if (Step==EStep::Approach || Step==EStep::Return)
            {
                if (!PositionSince)
                {
                    PositionSince = Now;
                    ReportAt = Now+2.;
                }
                if (Now>=ReportAt)
                {
                    UE_LOG(LogTemp,Display,TEXT("HitFeedback positioning step=%d distance=%.1f speed=%.1f key=%s hp=%d counters=%d"),
                        int32(Step),Approach.Distance,Local->GetVelocity().Size(),*Approach.Held.ToString(),
                        Local->Health(),Beast->Counterattacks());
                    ReportAt = Now+2.;
                }
                if (!Local->Health() || Now-PositionSince>8.) return Fail(TEXT("键鼠站位未完成"));
            }
            else PositionSince = 0.;
            const auto& Moves = Local->Actions();
            switch (Step)
            {
            case EStep::Equip:
                if (Moves.Current()!=EGHMotion::Idle || Moves.IsPredicting()) return false;
                if (Local->HeldItem()!=(Route[Index].Sword ? EGHHeldItem::Sword : EGHHeldItem::Empty))
                {
                    if (!Tap(Route[Index].Sword ? EKeys::K : EKeys::X)) return Fail(TEXT("快捷键换装失败"));
                    Next = Now+.35;
                }
                Step = EStep::Approach;
                return false;
            case EStep::Approach:
                if (Local->HeldItem()!=(Route[Index].Sword ? EGHHeldItem::Sword : EGHHeldItem::Empty))
                    return Fail(TEXT("武器不匹配"));
                if (!Approach.Ready(*Local,*Beast,Route[Index].Distance,12.)) return false;
                if (Index==3)
                {
                    if (!Key(EKeys::W,true)) return Fail(TEXT("移动输入失败"));
                    StopAt = Now+.17;
                }
                Previous = Beast->Health();
                if (!Mouse(EKeys::LeftMouseButton,true) || Journal->LastRequest().Action!=EGHAction::Charge ||
                    Moves.HeldMs()<0 || !Mouse(EKeys::LeftMouseButton,false)) return Fail(TEXT("真实轻点失败"));
                Press = Moves.View().Frame.PressId;
                if (!Press) Press = Journal->LastRequest().Motion.ChargeId;
                Step = EStep::Result;
                return false;
            case EStep::Result:
            {
                if (Own.Num()<=Index) return false;
                const auto& Event = Own[Index];
                const auto& Frame = Moves.AuthorityFrame();
                const auto Strike = Route[Index];
                // 该用例固定默认参数。两次站定出手应在同一半径，第三次退到 3 米，即使坡面高差也越界仍属过远。
                const float Reach = Strike.Sword ? 230.f : 170.f;
                if ((Index<3 && FMath::Abs(Event.DistanceCm-Strike.Distance)>20.) ||
                    (Index==1 && FMath::Abs(Event.DistanceCm-Own[0].DistanceCm)>3.f) ||
                    (Event.DistanceCm<=Reach)!=Strike.Hit ||
                    (Strike.Hit && FMath::Abs(Event.HeightCm)>100.f))
                    return Fail(TEXT("专服触及距离或命中高差不符"));
                if (Event.OriginPress!=Press || Event.Other!=Beast || Event.Encounter!=Beast->Encounter() ||
                    !Event.Matches(*Local) || Event.bSword!=Strike.Sword || Event.Combo!=1 || Event.Tier ||
                    Event.Outcome!=(Strike.Hit ? EGHImpactOutcome::Hit : EGHImpactOutcome::Miss) ||
                    Event.Reason!=(Strike.Hit ? EGHMissReason::None : EGHMissReason::Range) ||
                    Event.Applied!=(Strike.Hit ? 20 : 0) || !Event.EventSeq ||
                    (Index && (Event.Instance<=Own[Index-1].Instance || Event.EventSeq<=Own[Index-1].EventSeq)))
                    return Fail(TEXT("结果、来源、实扣或出手顺序错误"));
                if (Frame.OriginPress!=Press || Beast->Health()!=Previous-Event.Applied || StopAt) return false;
                if (Frame.Instance!=Event.Instance || Frame.BeginMs<=0 || Frame.EndMs<=Frame.BeginMs ||
                    Event.ServerMs-Frame.StartedMs<(Strike.Hit ? Frame.BeginMs : Frame.EndMs))
                    return Fail(TEXT("提前命中或挥空未等到窗口结束"));
                PoseTests::CaptureFrame(*FString::Printf(TEXT("Impact%d"),Index),true);
                Step = ++Index==4 ? EStep::Return : EStep::Equip;
                Next = Now+.66;
                return false;
            }
            case EStep::Return:
                if (!bFirst)
                {
                    Step = EStep::Verify;
                    break;
                }
                if (!Approach.Ready(*Local,*Beast,380.)) return false;
                Shakes = Counts.AttackShakes;
                if (!Tap(EKeys::U)) return Fail(TEXT("换手信号失败"));
                Step = EStep::Observe;
                return false;
            case EStep::Observe:
                if (Counts.AttackShakes!=Shakes) return Fail(TEXT("旁观者受到他人的攻击镜震"));
                if (Remote.Num()!=2 || Beast->Health()!=(bFirst ? 40 : 80)) return false;
                for (int32 I=0; I<2; ++I)
                {
                    const auto& Event = Remote[I];
                    if (Event.Other!=Beast || Event.Encounter!=Beast->Encounter() || Event.Applied!=20 ||
                        Event.Control || Event.Life!=Peer->Actions().Life() || Event.bSword!=(I==0) || Event.Outcome!=EGHImpactOutcome::Hit ||
                        !Event.EventSeq || (I && Event.EventSeq<=Remote[0].EventSeq))
                        return Fail(TEXT("远端结算不符"));
                }
                if (!bFirst && Peer->HeldItem()!=EGHHeldItem::Bow) return false;
                Step = bFirst ? EStep::Verify : EStep::Equip;
                Next = Now+.5;
                return false;
            default: break;
            }
            if (!bWalked || Own.Num()!=4 || Remote.Num()!=2 || Beast->Health()!=40 ||
                Counts.Hits!=4 || Counts.LocalHits!=2 || Counts.Misses!=2 || Counts.Duplicates || Counts.AttackShakes>2)
                return Fail(*Router->Summary());
            // 只在开了调试采帧的会话中读取姿态历史，不拿专服距离代替手或剑的测量值。
            for (const auto& S : Router->Samples)
            {
                if (S.Pawn!=Local || S.Applied<=0 || S.Radius<=0) continue;
                int32 Offset = 0;
                const float Gap = Router->ClosestGap(S,Offset);
                if (Gap<MAX_flt)
                    UE_LOG(LogTemp,Display,TEXT("HitPose press=%d offset_ms=%d gap_cm=%.1f age_ms=%lld"),
                        S.Press,Offset,Gap,S.Age);
            }
            UE_LOG(LogTemp,Display,TEXT("NetworkHitFeedback OK first=%d own=2 remote=2 miss=2 hp=40 shakes=%d"),
                bFirst,Counts.AttackShakes);
            if (!SaveMix()) return Fail(TEXT("输出混音静音或写入失败"));
            if (!bSoak)
            {
                // 原有双端断言结束后，单独验证表现订阅者无需野兽视图也能收到命中。
                auto* Probe = World->SpawnActor<AGHCombatTargetProbe>(Local->GetActorLocation(),FRotator::ZeroRotator);
                if (!Probe) return Fail(TEXT("创建客户端非兽目标失败"));
                int32 Reactions = 0;
                const auto Handle = Router->OnTargetReaction.AddLambda(
                    [&](AActor& Actor, const FGHTargetReaction& Hit){ if (&Actor==Probe && Hit.bRanged) ++Reactions; });
                auto Event = FGHImpactEvent::Contact(*Local,*Probe,EGHImpactSource::Arrow,
                    Probe->GetActorLocation(),FVector::ForwardVector);
                Event.ServerMs = FMath::FloorToInt64(1000.*World->GetGameState()->GetServerWorldTimeSeconds());
                Event.Applied = 10;
                const auto Baseline = Router->Stats();
                const auto Empty = [](const auto& Hints){ return !Hints.bArrow && !Hints.bFirearm && !Hints.bTooFar; };
                Router->TakeAimHints(*Local);
                auto Late = Event;
                Late.EventSeq = MAX_int64;
                Late.Control = 0;
                Router->Receive(*Local,Late);
                Late.Control = Event.Control + 1;
                Router->Receive(*Local,Late);
                ++Late.Encounter;
                const int32 Waiting = Router->Pending.Num();
                Router->Receive(*Local,Late);
                const bool bQueued = Router->Pending.Num() == Waiting + 1;
                Event.Encounter = ++Probe->Generation;
                Router->Tick(0.f);
                const bool bIgnored = bQueued && Router->Pending.Num() == Waiting && !Reactions && Empty(Router->TakeAimHints(*Local)) &&
                    Counts.Stale == Baseline.Stale + 3 && Counts.LocalHits == Baseline.LocalHits &&
                    Counts.Numbers == Baseline.Numbers && Counts.AttackShakes == Baseline.AttackShakes;

                Event.EventSeq = MAX_int64 - 3;
                Router->Receive(*Local,Event);
                ++Probe->Generation;
                ++Event.EventSeq;
                Router->Receive(*Local,Event);
                Router->OnTargetReaction.Remove(Handle);
                Event.Encounter = Probe->Generation;
                Event.Source = EGHImpactSource::Firearm;
                ++Event.EventSeq;
                Router->Receive(*Local,Event);
                Event.Source = EGHImpactSource::Melee;
                Event.Outcome = EGHImpactOutcome::Miss;
                Event.Reason = EGHMissReason::Range;
                ++Event.EventSeq;
                Router->Receive(*Local,Event);
                Probe->Destroy();
                if (!bIgnored) return Fail(TEXT("公开、错控或等待目标复制的旧命中触发个人反馈"));
                if (Reactions!=1) return Fail(TEXT("非兽目标未响应命中或重播了旧代反馈"));
                if (!Empty(Router->TakeAimHints(*Peer.Get()))) return Fail(TEXT("旁观角色取走本人提示"));
                const auto Hints = Router->TakeAimHints(*Local);
                if (!Hints.bArrow || !Hints.bFirearm || !Hints.bTooFar || !Empty(Router->TakeAimHints(*Local)))
                    return Fail(TEXT("本人弓枪与过远提示未合并或重复消费"));
                // 模拟在轨道视角收到提示，回到地表取出前已经重控或复活。
                auto& Source = Router->Sources.FindChecked(Local);
                for (const auto Old : {FGHActionEpoch(Event.Control+1,Event.Life), FGHActionEpoch(Event.Control,Event.Life-1)})
                {
                    TGuardValue<FGHActionEpoch> Restore(Source.Epoch, Old);
                    Source.Hints = Hints;
                    if (!Empty(Router->TakeAimHints(*Local))) return Fail(TEXT("重控或复活后误播旧提示"));
                }
                if (!Empty(Router->TakeAimHints(*Local))) return Fail(TEXT("失效提示未清理"));
                return true;
            }
            Step = EStep::Soak;
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHitFeedbackNetworkTest,"GalaxyHaven.Network.HitFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHitFeedbackNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::HitFeedbackTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
