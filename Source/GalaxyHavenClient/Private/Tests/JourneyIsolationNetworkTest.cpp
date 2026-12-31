#include "Journey/GHJourney.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"
#include "Tests/GHPoseReady.h"

namespace GH::JourneyIsolation
{
    using A = EGHAction;
    using R = EGHResult;
    enum class EStep
    {
        Meet, Camp, Hunt, Start, Press, WaitReady, Release, Replay, Verify, Observe,
        SecondPress, WrongPress, InvalidRelease, RetryRelease
    };

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        PoseTests::FReadyPair Pair;
        TWeakObjectPtr<AGHPlanetCharacter> Peer;
        EStep Step = EStep::Meet;
        double Started = FPlatformTime::Seconds();
        int32 InitialWood = 0, InitialPlanks = 0;
        int32 Pending = 0, Origin = 0, Instance = 0, SecondPress = 0;
        FGHJourneyRequest Held;
        bool bDriver = false, bCharged = false;

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("JourneyIsolation %s 操作端=%d 阶段=%d 请求=%d 来源=%d"),
                Reason, bDriver, int32(Step), Pending, Origin));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 60.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            const auto* InventoryComponent = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Journey || !InventoryComponent ||
                World->GetNetMode() != NM_Client || !World->GetGameState()) return false;
            const auto& Bag = InventoryComponent->GetSnapshot();
            const auto& State = Journey->State();
            const auto& Workplace = State.Production.Places.Last();
            const auto& Reply = Journey->Last();

            if (Step == EStep::Meet)
            {
                if (!Bag.Revision || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    if (Local->GetPlayerState()->GetPlayerId() == Other->GetPlayerState()->GetPlayerId()) continue;
                    Peer = Other;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
                    if (!Pair.Ready(*Local, *Other, bDriver)) return false;
                    InitialWood = Bag.Quantity(Inventory::Wood);
                    InitialPlanks = Bag.Quantity(Inventory::Plank);
                    Step = EStep::Camp;
                    Pending = Journey->Send(A::Open);
                    break;
                }
                return false;
            }
            if (!Peer.IsValid()) return Fail(TEXT("同伴离开"));
            const auto& Moves = (bDriver ? Local : Peer.Get())->Actions();
            const auto& Frame = Moves.AuthorityFrame();
            bCharged |= Frame.PressId != 0;
            if (Frame.Motion == EGHMotion::Heavy)
            {
                if (!Frame.OriginPress || (Instance && Instance != Frame.Instance) ||
                    (Origin && Origin != Frame.OriginPress)) return Fail(TEXT("重复出手或按压编号改变"));
                Origin = Frame.OriginPress;
                Instance = Frame.Instance;
            }
            if (Pending)
            {
                if (Reply.Id != Pending || (Step == EStep::Replay && !Reply.bReplay)) return false;
                const auto Expected = Step == EStep::InvalidRelease ? R::Invalid :
                    (Step == EStep::WrongPress || Step == EStep::RetryRelease) ? R::NotReady : R::Success;
                if (Reply.Result != Expected || Reply.bReplay != (Step == EStep::Replay))
                    return Fail(*FString::Printf(TEXT("预期裁决=%d 实际=%d"), int32(Expected), int32(Reply.Result)));
                if (State.Revision < Reply.Revision || Bag.Revision < Reply.Inventory ||
                    Bag.Layout.Version < Reply.Layout) return false;
                Pending = 0;
            }
            if (!IsValid(State.Camp)) return false;
            const auto Finish = [&]()
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkJourneyIsolation OK driver=%d hp=60 order=%d origin=%d instance=%d"),
                    bDriver, Workplace.Order.Id, Origin, Instance);
                return true;
            };
            auto* Beast = State.Camp->Beast.Get();
            if (Step == EStep::Camp)
            {
                Step = bDriver ? EStep::Hunt : EStep::Observe;
                if (bDriver) Pending = Journey->Send(A::Hunt);
                return false;
            }
            if (!IsValid(Beast)) return false;
            if (Beast->Health() != 120 && Beast->Health() != 60) return Fail(TEXT("重击伤害或次数异常"));
            switch (Step)
            {
            case EStep::Observe:
                if (Workplace.Order.Id || Workplace.Order.Stage != EGHOrder::Idle || Bag.Quantity(Inventory::Wood) != InitialWood ||
                    Bag.Quantity(Inventory::Plank) != InitialPlanks || State.Wallet.Balance || State.Loot.Pending)
                    return Fail(TEXT("旁观者账目异常"));
                if (!Instance || Beast->Health() != 60 || Moves.Current() != EGHMotion::Idle) return false;
                return bCharged ? Finish() : Fail(TEXT("未观察到远端蓄力"));
            case EStep::Hunt:
                if (!Approach.Ready(*Local,*Beast)) return false;
                Pending = Journey->SendDefinition(A::StartRecipe, 2001);
                if (!Pending) return Fail(TEXT("未能提交锯木工单"));
                Step = EStep::Start;
                return false;
            case EStep::Start:
                if (Reply.Action != A::StartRecipe || Reply.DefinitionId != 2001 ||
                    Workplace.Order.Stage != EGHOrder::Running || Workplace.Order.Id != 1 ||
                    Bag.Quantity(Inventory::Wood) != InitialWood-2) return Fail(TEXT("开工状态错误"));
                // 按实际完工时点安排蓄力，为网络往返和满蓄留出余量。
                if (Workplace.Order.EndTime-World->GetGameState()->GetServerWorldTimeSeconds() > 2.2) return false;
                Origin = Pending = Journey->Send(A::Charge, 0, Beast);
                Step = EStep::Press;
                return false;
            case EStep::Press:
                if (Workplace.Order.Stage != EGHOrder::Running || Reply.Motion.PressId != Origin)
                    return Fail(TEXT("未在完工前确认按压"));
                Held = Journey->LastRequest();
                Held.Action = A::ReleaseCharge;
                Held.Motion.ChargeId = Origin;
                ++Held.Id;
                Step = EStep::WaitReady;
                return false;
            case EStep::WaitReady:
                if (Workplace.Order.Stage != EGHOrder::Ready || Moves.ChargePercent() < 100) return false;
                if (State.Revision != Held.Journal+1 || Held.Inventory != Bag.Revision ||
                    Held.Layout != Bag.Layout.Version || Held.Motion.Encounter != Beast->Encounter() || Frame.PressId != Origin)
                    return Fail(TEXT("完工交错期间除日志外的状态发生变化"));
                // 复用完工前封存的请求，避免 Send 再取最新日志而漏测旧版本。
                Journey->ServerAct(Held);
                Pending = Held.Id;
                Step = EStep::Release;
                return false;
            case EStep::Release:
                if (Reply.bReplay || Reply.Motion.Motion != EGHMotion::Heavy || Reply.Motion.OriginPress != Origin)
                    return Fail(TEXT("首次松键未触发唯一重击"));
                Journey->ServerAct(Held);
                Pending = Held.Id;
                Step = EStep::Replay;
                return false;
            case EStep::Replay:
            {
                if (!Instance || Moves.Current() != EGHMotion::Idle || Beast->Health() != 60) return false;
                FGHJourneyRequest Collect;
                Collect.Motion.Capture(*Local);
                Collect.Action = A::Collect;
                Collect.Id = Held.Id + 1;
                Collect.Journal = State.Revision;
                Collect.Inventory = Bag.Revision;
                Collect.Layout = Bag.Layout.Version;
                Collect.OrderId = Workplace.Order.Id;
                Collect.OrderStage = Workplace.Order.Stage;
                Journey->ServerAct(Collect);
                Pending = Collect.Id;
                Step = EStep::Verify;
                return false;
            }
            case EStep::Verify:
                if (Workplace.Order.Stage != EGHOrder::Collected || Workplace.Order.Id != 1 || Beast->Health() != 60 ||
                    Bag.Quantity(Inventory::Plank) != InitialPlanks+1 || Bag.Quantity(Inventory::Wood) != InitialWood-2)
                    return Fail(TEXT("领取或伤害结算异常"));
                // 新按压仍锁定同一只训练兽。用不同请求号分别检查旧按压和非法目录字段。
                Held.Action = A::Charge;
                Held.Id = Reply.Id + 1;
                Held.Motion.ChargeId = 0;
                Held.Journal = State.Revision;
                Held.OrderStage = Workplace.Order.Stage;
                Held.Inventory = Bag.Revision;
                Held.Layout = Bag.Layout.Version;
                SecondPress = Pending = Held.Id;
                Journey->ServerAct(Held);
                Step = EStep::SecondPress;
                return false;
            case EStep::SecondPress:
                if (Reply.Motion.PressId != SecondPress) return Fail(TEXT("未建立新按压"));
                Held.Action = A::ReleaseCharge;
                Held.Motion.ChargeId = Origin;
                Pending = ++Held.Id;
                Journey->ServerAct(Held);
                Step = EStep::WrongPress;
                return false;
            case EStep::WrongPress:
                if (Reply.Motion.PressId != SecondPress) return Fail(TEXT("旧号清除了新按压"));
                Held.Motion.ChargeId = SecondPress;
                Held.DefinitionId = 1004;
                Pending = ++Held.Id;
                Journey->ServerAct(Held);
                Step = EStep::InvalidRelease;
                return false;
            case EStep::InvalidRelease:
                if (Reply.Motion.PressId || Reply.Motion.QueuedId) return Fail(TEXT("非法松键仍保留按压"));
                Held.DefinitionId = 0;
                Pending = ++Held.Id;
                Journey->ServerAct(Held);
                Step = EStep::RetryRelease;
                return false;
            case EStep::RetryRelease:
                if (Reply.Motion.PressId || Reply.Motion.QueuedId || Beast->Health() != 60 ||
                    State.Revision != Held.Journal || Bag.Revision != Held.Inventory || Bag.Layout.Version != Held.Layout)
                    return Fail(TEXT("已清理的松键产生额外结算"));
                return Finish();
            default: return Fail(TEXT("未知阶段"));
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJourneyIsolationTest,"GalaxyHaven.Network.JourneyIsolation",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHJourneyIsolationTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::JourneyIsolation::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
