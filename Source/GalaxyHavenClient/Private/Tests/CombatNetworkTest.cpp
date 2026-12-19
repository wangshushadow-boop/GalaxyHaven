#include "Combat/GHTrainingBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Action/GHActions.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"

namespace GH::CombatNetworkTests
{
    enum class EStep { Join, Camp, Summon, Windup, Guard, Result, Replay, Stable };

    struct FRun
    {
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        const bool bGuard;
        const double Started = FPlatformTime::Seconds();
        EStep Step = EStep::Join;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        TWeakObjectPtr<AGHTrainingBeast> Target;
        FGHJourneyRequest Request;
        FGHReceipt Original;
        bool bPending = false;
        bool bFirst = false;
        int32 Encounter = 0;
        int32 Serial = 0;
        double Resume = 0;

        FRun(FAutomationTestBase& InTest, bool bInGuard) : Test(InTest), bGuard(bInGuard) {}

        bool Fail(const TCHAR* Reason)
        {
            const auto* Beast = Target.Get();
            Test.AddError(FString::Printf(TEXT("Network%s %s 甲=%d 步骤=%d 请求=%d 序号=%d 兽生命=%d 反击=%d"),
                bGuard ? TEXT("Guard") : TEXT("MultiHit"), Reason, bFirst, int32(Step), Request.Id, Serial,
                Beast ? Beast->Health() : -1, Beast ? Beast->Counterattacks() : -1));
            return true;
        }

        bool Send(UGHJourney& Journey, EGHAction Action, EStep Next)
        {
            if (!Journey.Send(Action)) return Fail(TEXT("请求未发出"));
            Request = Journey.LastRequest();
            bPending = true;
            Step = Next;
            return false;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 90.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Journey || !Inventory ||
                World->GetNetMode() != NM_Client || !World->GetGameState()) return false;
            const double Now = World->GetTimeSeconds();
            const auto& Bag = Inventory->GetSnapshot();
            const auto& Journal = Journey->State();
            const auto& Reply = Journey->Last();
            const auto Motion = bGuard ? EGHMotion::Guard : EGHMotion::MultiHit;
            if (!Bag.Revision || !Bag.Layout.Version) return false;
            if (bPending)
            {
                const bool bReplay = Step == EStep::Replay;
                // 重放沿用原流水号，在新回执到达前 Last() 仍指向首次成功。
                if (Reply.Id != Request.Id || (bReplay && !Reply.bReplay && Reply.Result == EGHResult::Success))
                    return false;
                if (Reply.Action != Request.Action || Reply.Result != EGHResult::Success || Reply.bReplay != bReplay)
                    return Fail(*FString::Printf(TEXT("操作=%d 结果=%d 重放=%d"),
                        int32(Reply.Action), int32(Reply.Result), Reply.bReplay));
                if (Journal.Revision < Reply.Revision || Bag.Revision < Reply.Inventory ||
                    Bag.Layout.Version < Reply.Layout) return false;
                if (Step == EStep::Result || bReplay)
                {
                    if (Reply.Motion.Motion != Motion || Reply.Motion.Serial <= 0)
                        return Fail(TEXT("启动回执缺少预期权威动作"));
                    if (bReplay && (Reply.Motion.Serial != Original.Motion.Serial ||
                        Reply.Revision != Original.Revision || Reply.Inventory != Original.Inventory ||
                        Reply.Layout != Original.Layout)) return Fail(TEXT("重放改变了动作或业务回执"));
                    if (!bReplay) Original = Reply;
                }
                bPending = false;
            }

            if (Step == EStep::Join)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                const int32 Player = Local->GetPlayerState()->GetPlayerId();
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    const int32 Peer = Other->GetPlayerState()->GetPlayerId();
                    if (Player == Peer) continue;
                    Partner = Other;
                    bFirst = Player < Peer;
                    return Send(*Journey, EGHAction::Open, EStep::Camp);
                }
                return false;
            }
            if (!Partner.IsValid()) return Fail(TEXT("另一名角色失去同步"));
            if (!IsValid(Journal.Camp)) return false;
            const auto* Fighter = bFirst ? Local : Partner.Get();
            const auto* Spectator = bFirst ? Partner.Get() : Local;
            if (Spectator->Health() != 100 || Spectator->Stamina() != 100 ||
                Spectator->Actions().LastCounter().Volley || (!bFirst && Fighter->Stamina() != 100))
                return Fail(TEXT("旁观者被结算或远端体力泄漏"));

            if (Step == EStep::Camp)
            {
                // 攻击者召唤，训练兽优先落在其正前方。另一端只观察公共状态。
                if (bFirst)
                {
                    if (!Resume) Resume = Now + 1.;
                    if (Now < Resume) return false;
                    return Send(*Journey, EGHAction::Hunt, EStep::Summon);
                }
                Step = EStep::Summon;
            }
            auto* Beast = Journal.Camp->Beast.Get();
            if (Step == EStep::Summon)
            {
                if (!IsValid(Beast) || !Beast->Encounter()) return false;
                Encounter = Beast->Encounter();
                Target = Beast;
                if (bFirst)
                {
                    if (Beast->Health() != 120 || Beast->Counterattacks()) return Fail(TEXT("非初始训练兽"));
                    if (!bGuard) return Send(*Journey, EGHAction::MultiHit, EStep::Result);
                    if (!Approach.Ready(*Local,*Beast)) return false;
                    if (!Journey->Send(EGHAction::Charge, 0, Beast)) return Fail(TEXT("按下普攻失败"));
                    return Send(*Journey, EGHAction::ReleaseCharge, EStep::Windup);
                }
                Step = EStep::Result;
            }
            if (!IsValid(Beast) || Beast != Target.Get() || Beast->Encounter() != Encounter)
                return Fail(TEXT("训练兽或遭遇代次改变"));
            const auto& Moves = Fighter->Actions();
            if (Step == EStep::Windup)
            {
                if (Beast->Counterattacks()) return Fail(TEXT("首次反击前未收到预警"));
                if (Beast->Phase() != EGHBeastPhase::Windup || Beast->Health() != 100) return false;
                Resume = Now + .48;
                Step = EStep::Guard;
            }
            if (Step == EStep::Guard)
            {
                if (Beast->Counterattacks()) return Fail(TEXT("举盾前已反击"));
                if (Now < Resume || Moves.Current() != EGHMotion::Idle) return false;
                return Send(*Journey, EGHAction::Guard, EStep::Result);
            }

            // 角色、训练兽、属性和控制器回执各自同步。允许跳过连击中间帧与短暂的反击动作。
            const auto& Frame = Moves.AuthorityFrame();
            const int32 ExpectedHP = bGuard ? 100 : 80;
            if (Beast->Health() < ExpectedHP || (Serial && Frame.Serial != Serial))
                return Fail(TEXT("重复伤害或动作序号改变"));
            if (bFirst && (Journal.Revision != Original.Revision || Bag.Revision != Original.Inventory ||
                Bag.Layout.Version != Original.Layout)) return Fail(TEXT("战斗中业务版本改变"));
            if (Frame.Motion != Motion || Frame.Serial <= 0 || Beast->Health() != ExpectedHP) return false;
            if (bFirst && Frame.Serial != Original.Motion.Serial) return Fail(TEXT("角色与启动回执序号不一致"));
            Serial = Frame.Serial;
            if (bGuard)
            {
                const auto& Report = Moves.LastCounter();
                if (Beast->Counterattacks() > 1 || Fighter->Health() < 95 || (bFirst && Fighter->Stamina() < 90))
                    return Fail(TEXT("重复反击或格挡扣减错误"));
                if (!Beast->Counterattacks() || !Report.Volley || Fighter->Health() == 100 ||
                    (bFirst && Fighter->Stamina() == 100)) return false;
                if (Report.Volley != 1 || Report.Serial != Serial || Report.Outcome != EGHDefenseOutcome::Blocked ||
                    Report.bStaggered || Report.bDowned || Report.Applied != 5 || Fighter->Health() != 95 ||
                    (bFirst && Fighter->Stamina() != 90)) return Fail(TEXT("格挡报告、生命或私人体力不符"));
            }
            else if (bFirst && Step == EStep::Result)
            {
                Journey->ServerAct(Request);
                bPending = true;
                Step = EStep::Replay;
                return false;
            }
            if (Step != EStep::Stable)
            {
                Step = EStep::Stable;
                Resume = Now + .4;
            }
            if (Now < Resume) return false;
            if (bGuard)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkGuard OK first=%d serial=%d applied=5 hp=95"), bFirst, Serial);
            }
            else
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkMultiHit OK first=%d serial=%d applied=40 hp=80"), bFirst, Serial);
            }
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGuardNetworkTest, "GalaxyHaven.Network.Guard",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHGuardNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::CombatNetworkTests::FRun>(*this, true);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMultiHitNetworkTest, "GalaxyHaven.Network.MultiHit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHMultiHitNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::CombatNetworkTests::FRun>(*this, false);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
