#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "UI/Debug/GHDebugWindowSubsystem.h"
#include "UI/Debug/SGHDebugPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"

namespace GH::HitDebug
{
    using P = EGHParam;
    enum class EStep { Meet, Camp, Ready, Denied, Invalid, First, Pressed, Apply, Stale, Release, Hit, Second, Miss, Reset, Watch };

    // 从同一位置连续两次满蓄。第一次按住时缩短距离，第二次才应该够不到。
    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        ~FRun() { UGHActions::Impact.Remove(Subscription); }

        FAutomationTestBase& Test;
        double Since = FPlatformTime::Seconds();
        EStep Step = EStep::Meet;
        MeleeTests::FApproach Approach;
        TWeakObjectPtr<AGHPlanetCharacter> Fighter;
        FDelegateHandle Subscription;
        int32 Request = 0, Revision = 0;
        bool bOldWindow = false, bNewWindow = false, bSawPatch = false;
        TArray<FGHImpactEvent> Events;

        void Capture(AGHPlanetCharacter& Pawn, const FGHImpactEvent& Event)
        {
            if (&Pawn == Fighter.Get() && Event.Source == EGHImpactSource::Melee) Events.Add(Event);
        }

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("HitDebug %s 阶段=%d 请求=%d 事件=%d 窗口=%d/%d 距离=%.1f"),
                Why, int32(Step), Request, Events.Num(), bOldWindow, bNewWindow, Approach.Distance));
            return true;
        }

        bool LocalFeedback(APlayerController& PC, UGHDebugComponent& Service)
        {
            auto* Store = Service.Tuning();
            auto* Sub = PC.GetLocalPlayer()->GetSubsystem<UGHDebugWindowSubsystem>();
            if (!Sub) return false;
            Sub->Open();
            auto Panel = Sub->GetPanel();
            if (!Panel) return false;
            Panel->Edit(P::ShakeScale, 0.);
            const bool bOff = Store->Get(P::ShakeScale) == 0.;
            Panel->Undo();
            const bool bOriginal = Store->Get(P::ShakeScale) == 1.;
            Panel->Undo(true);
            const bool bAlternate = Store->Get(P::ShakeScale) == 0.;
            Panel->Edit(P::ShakeScale, 0., true);
            Panel->Edit(P::StrongStopMs, 0.);
            Panel->Edit(P::NumberMs, 0.);
            Panel->Edit(P::ContactVolume, 0.);
            const bool bMuted = Store->Get(P::StrongStopMs) == 0. && Store->Get(P::NumberMs) == 0. &&
                Store->Get(P::ContactVolume) == 0.;
            Panel->Edit(P::StrongStopMs, 0., true);
            Panel->Edit(P::NumberMs, 0., true);
            Panel->Edit(P::ContactVolume, 0., true);
            Sub->Close();
            const int32 Before = Store->Revision(P::FreshMs);
            const int32 Invalid = Service.Submit({{P::FreshMs,200},{P::ExpireMs,200},{P::NumberMs,0}});
            return bOff && bOriginal && bAlternate && bMuted && Invalid && Service.Last().Status == TEXT("Invalid") &&
                Store->Revision(P::FreshMs) == Before && LocalDefaults(*Store);
        }

        static bool LocalDefaults(const UGHDebugTuning& Store)
        {
            for (const auto Id : {P::ShakeScale, P::StrongStopMs, P::NumberMs, P::ContactVolume})
                if (Store.Get(Id) != Store.Baseline(Id)) return false;
            return true;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            if (FPlatformTime::Seconds() - Since > 75.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Service = PC ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
            if (!Pawn || !Journal || !Service || !Service->SessionId() || !Service->Tuning() ||
                World->GetNetMode() != NM_Client) return false;
            auto* Store = Service->Tuning();
            const bool bWriter = Service->CanWrite();
            const auto& Last = Service->Last();
            AGHPlanetCharacter* Peer = nullptr;
            for (auto* Actor : TActorRange<AGHPlanetCharacter>(World))
                if (Actor->GetLocalRole() == ROLE_SimulatedProxy) { Peer = Actor; break; }
            if (!Peer) return false;
            if (Step == EStep::Meet)
            {
                const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                if (!Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
                    !View || !View->HasMouseCapture() || View->GetType() != TEXT("SGHPlanetView")) return false;
                Fighter = bWriter ? Pawn : Peer;
                Subscription = UGHActions::Impact.AddRaw(this, &FRun::Capture);
                Revision = Store->Revision(P::FistReachCm);
                if (!Tap(EKeys::J)) return Fail(TEXT("无法连接营地"));
                Step = EStep::Camp;
                return false;
            }
            const auto* Camp = Journal->State().Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step == EStep::Camp)
            {
                if (!Tap(EKeys::J) || (bWriter && !Journal->Send(EGHAction::Hunt))) return Fail(TEXT("准备训练兽失败"));
                Step = EStep::Ready;
                return false;
            }
            const auto* Beast = Camp->Beast.Get();
            if (!IsValid(Beast) || !Fighter.IsValid()) return false;
            const auto& Moves = Fighter->Actions();
            const auto& Frame = Moves.AuthorityFrame();
            if (Frame.Motion == EGHMotion::Heavy && Frame.Tier == 3)
            {
                bOldWindow |= Frame.BeginMs == 200;
                bNewWindow |= Frame.BeginMs == 240;
            }
            const bool bPatched = Store->Revision(P::FistReachCm) == Revision + 1 &&
                Store->Get(P::FistReachCm) == 30. && Store->Get(P::FullContactBeginMs) == 240.;
            bSawPatch |= bPatched;
            if (!bWriter && !LocalDefaults(*Store)) return Fail(TEXT("观察端本机反馈被修改"));

            switch (Step)
            {
            case EStep::Ready:
                if (!bWriter)
                {
                    FGHDebugBatch Batch;
                    Batch.Request = 10;
                    Batch.Session = Service->SessionId();
                    Batch.Changes = {{P::FistReachCm,200}};
                    if (Service->Submit(Batch.Changes)) return Fail(TEXT("观察端能提交权威项"));
                    Service->ServerApply(Batch);
                    Step = EStep::Denied;
                    return false;
                }
                if (Peer->HeldItem() != EGHHeldItem::Bow || !Approach.Ready(*Pawn, *Beast)) return false;
                Request = Service->Submit({{P::FullContactBeginMs,300},{P::FistReachCm,30}});
                Step = EStep::Invalid;
                return false;
            case EStep::Denied:
                if (Last.Request != 10) return false;
                if (Last.Status != TEXT("Denied") || !Tap(EKeys::U)) return Fail(TEXT("未拒绝越权请求或观察端未就绪"));
                Step = EStep::Watch;
                return false;
            case EStep::Invalid:
                if (Last.Request != Request) return false;
                if (Last.Status != TEXT("Invalid") || Store->Revision(P::FistReachCm) != Revision ||
                    Store->Get(P::FistReachCm) != 125.) return Fail(TEXT("非法时间窗未整批拒绝"));
                Step = EStep::First;
                return false;
            case EStep::First:
                if (!Mouse(EKeys::LeftMouseButton,true)) return Fail(TEXT("首次按压失败"));
                Step = EStep::Pressed;
                return false;
            case EStep::Pressed:
                if (!Frame.PressId) return false;
                Request = Service->Submit({{P::FullContactBeginMs,240},{P::FistReachCm,30}});
                Step = EStep::Apply;
                return false;
            case EStep::Apply:
                if (Last.Request != Request) return false;
                if (!Last.Ok() || !bPatched) return Fail(TEXT("按住时原子调参失败"));
                Request = Service->Submit({{P::FistReachCm,245}}, Revision);
                Step = EStep::Stale;
                return false;
            case EStep::Stale:
                if (Last.Request != Request) return false;
                if (Last.Status != TEXT("Stale") || !bPatched) return Fail(TEXT("陈旧请求修改了权威参数"));
                Step = EStep::Release;
                return false;
            case EStep::Release:
            case EStep::Second:
                if (Moves.HeldMs() < Moves.ChargeTiming().FullMs + 160) return false;
                if (!Mouse(EKeys::LeftMouseButton,false)) return Fail(TEXT("松开失败"));
                Step = Step == EStep::Release ? EStep::Hit : EStep::Miss;
                return false;
            case EStep::Hit:
                if (!Events.Num() || !bOldWindow || Beast->Health() != 60 || Moves.Current() != EGHMotion::Idle)
                    return false;
                if (Events[0].Applied != 60 || Events[0].RuleRevision != Revision || Events[0].MeleeSector.X != 125. ||
                    !Mouse(EKeys::LeftMouseButton,true)) return Fail(TEXT("旧快照未生效或第二次按住失败"));
                Step = EStep::Second;
                return false;
            case EStep::Miss:
                if (Events.Num() < 2 || !bNewWindow) return false;
                if (Events.Num() != 2 || Events[1].Outcome != EGHImpactOutcome::Miss ||
                    Events[1].Reason != EGHMissReason::Range || Events[1].RuleRevision != Revision + 1 ||
                    Events[1].MeleeSector.X != 30. || Beast->Health() != 60) return Fail(TEXT("第二次按压未按新距离挥空"));
                if (!LocalFeedback(*PC, *Service)) return Fail(TEXT("F10 本机编辑、撤销重做、非法输入或复原失败"));
                Request = Service->Submit({{P::FullContactBeginMs,0,true},{P::FistReachCm,0,true}});
                Step = EStep::Reset;
                return false;
            case EStep::Reset:
                if (Last.Request != Request) return false;
                if (!Last.Ok()) return Fail(TEXT("恢复权威参数失败"));
                break;
            case EStep::Watch:
                if (Store->Revision(P::FistReachCm) < Revision + 2) return false;
                if (Events.Num() != 1 || Events[0].Applied != 60 || Events[0].RuleRevision != Revision || Events[0].MeleeSector.X != 125.)
                    return Fail(TEXT("观察端命中确认次数或版本错误"));
                break;
            default: return Fail(TEXT("未知步骤"));
            }
            if (!bOldWindow || !bNewWindow || !bSawPatch || Beast->Health() != 60 ||
                Store->Get(P::FistReachCm) != 125. || Store->Get(P::FullContactBeginMs) != 200. ||
                Store->Revision(P::FistReachCm) != Revision + 2) return Fail(TEXT("快照、复原或实扣不一致"));
            UE_LOG(LogTemp, Display, TEXT("NetworkHitDebug OK writer=%d old=200 new=240 hp=60 cues=%d"),
                bWriter, Events.Num());
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHitDebugNetworkTest, "GalaxyHaven.Network.HitDebug",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHitDebugNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::HitDebug::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
