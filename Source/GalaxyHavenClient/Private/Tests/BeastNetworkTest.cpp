#include "Combat/GHTrainingBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Data/GHOfferCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"

namespace GH::BeastTests
{
    using Phase = EGHBeastPhase;
    enum class EStep { Join, Accept, Summon, Alert, Fight, Down, Respawn, Rejected };

    struct FRun
    {
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        const double Started = FPlatformTime::Seconds();
        EStep Step = EStep::Join;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        TWeakObjectPtr<AGHTrainingBeast> Target;
        FGHJourneyRequest Pending;
        bool bAttacker = false;
        bool bWarned = false;
        bool bRetaliated = false;
        int32 Generation = 0;
        int32 Hits = 0;
        int32 Volleys = 0;
        double NextHit = 0;
        double DownAt = 0;
        double RefreshSeconds = 0;

        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}

        bool Fail(const TCHAR* Reason)
        {
            const auto* Beast = Target.Get();
            Test.AddError(FString::Printf(TEXT("NetworkBeastAI %s 攻击方=%d 步骤=%d 请求=%d 出手=%d 阶段=%d 兽生命=%d 反击=%d"),
                Reason, bAttacker, int32(Step), Pending.Id, Hits, Beast ? int32(Beast->Phase()) : -1,
                Beast ? Beast->Health() : -1, Beast ? Beast->Counterattacks() : -1));
            return true;
        }

        bool Wait(const UGHJourney& Journey, int32 RequestId, EStep Next)
        {
            if (!RequestId) return Fail(TEXT("无法发送请求"));
            Pending = Journey.LastRequest();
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
            const auto& Bag = Inventory->GetSnapshot();
            const auto& Journal = Journey->State();
            if (!Bag.Revision || !Bag.Layout.Version) return false;
            if (Pending.Id)
            {
                const auto& Reply = Journey->Last();
                if (Reply.Id != Pending.Id) return false;
                const auto Expected = Step == EStep::Rejected ? EGHResult::Stale : EGHResult::Success;
                if (Reply.Action != Pending.Action || Reply.bReplay || Reply.Result != Expected)
                    return Fail(*FString::Printf(TEXT("操作=%d 预期=%d 实际=%d 重放=%d"),
                        int32(Pending.Action), int32(Expected), int32(Reply.Result), Reply.bReplay));
                if (Journal.Revision < Reply.Revision || Bag.Revision < Reply.Inventory ||
                    Bag.Layout.Version < Reply.Layout) return false;
                if (Step == EStep::Rejected && (Reply.Revision != Pending.Journal ||
                    Reply.Inventory != Pending.Inventory || Reply.Layout != Pending.Layout))
                    return Fail(TEXT("拒绝时日志或背包版本不符"));
                Pending.Id = 0;
            }

            if (Step == EStep::Join)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                const int32 Player = Local->GetPlayerState()->GetPlayerId();
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    const int32 Peer = Other->GetPlayerState()->GetPlayerId();
                    if (Peer == Player) continue;
                    Partner = Other;
                    bAttacker = Player < Peer;
                    return Wait(*Journey, Journey->Send(EGHAction::Open), EStep::Accept);
                }
                return false;
            }
            if (!IsValid(Journal.Camp)) return false;
            if (Step == EStep::Accept)
                return Wait(*Journey, Journey->SendDefinition(EGHAction::Accept, Quests::DefaultQuest), EStep::Summon);
            if (Step == EStep::Summon)
            {
                // 旁观者先召唤，攻击者看见警戒再出手，确保双方都已经接取委托。
                if (Journal.Quest.Get(5001).Stage != EGHQuest::Active) return Fail(TEXT("未接取委托"));
                if (!bAttacker) return Wait(*Journey, Journey->Send(EGHAction::Hunt), EStep::Alert);
                Step = EStep::Alert;
            }

            auto* Beast = Journal.Camp->Beast.Get();
            if (!Partner.IsValid()) return Fail(TEXT("另一名角色失去同步"));
            const auto* Fighter = bAttacker ? Local : Partner.Get();
            const auto* Spectator = bAttacker ? Partner.Get() : Local;
            if (Spectator->Health() != 100 || (!bAttacker && (Journal.Loot.Pending || Journal.Quest.Get(5001).Stage != EGHQuest::Active)))
                return Fail(TEXT("旁观者受到伤害或获得击败奖励"));
            const double Now = World->GetGameState()->GetServerWorldTimeSeconds();
            if (Step == EStep::Alert)
            {
                if (!IsValid(Beast) || Beast->Phase() == Phase::Idle) return false;
                Target = Beast;
                if (Beast->Phase() != Phase::Alert || Beast->Health() != 120 || Beast->Counterattacks() ||
                    Fighter->Health() != 100 || Beast->Encounter() <= 0)
                    return Fail(TEXT("首次警戒状态错误"));
                Generation = Beast->Encounter();
                NextHit = Now + 1.5;
                Step = EStep::Fight;
            }
            if (!IsValid(Beast) || Beast != Target.Get()) return Fail(TEXT("训练兽被替换"));

            const int32 Count = Beast->Counterattacks();
            if (Step == EStep::Fight)
            {
                if (Beast->Encounter() != Generation) return Fail(TEXT("未倒地就更换遭遇"));
                if (!bWarned)
                {
                    if (Count || Fighter->Health() != 100) return Fail(TEXT("未收到预警就结算了反击"));
                    if (Beast->Phase() == Phase::Windup)
                    {
                        if (Beast->Health() != 100) return Fail(TEXT("首次预警时普攻伤害错误"));
                        bWarned = true;
                    }
                }
                // 角色和训练兽分属不同复制通道，在首次硬直内等待生命值和反击次数同时收敛。
                if (bWarned && Count == 1 && Fighter->Health() == 90 && Beast->Phase() == Phase::Recover)
                    bRetaliated = true;
                if (Beast->Phase() == Phase::Down)
                {
                    if (!bRetaliated || Beast->Health() || (bAttacker && Hits != 6))
                        return Fail(TEXT("倒地前未正确完成反击或六次普攻"));
                    DownAt = Now;
                    Volleys = Count;
                    Step = EStep::Down;
                }
                else
                {
                    if (!bAttacker || Now < NextHit || (Hits && !bRetaliated) || Hits >= 6) return false;
                    if (!Approach.Ready(*Local,*Beast)) return false;
                    if (Beast->Health() != 120 - 20 * Hits) return Fail(TEXT("普攻伤害不符"));
                    ++Hits;
                    NextHit = Now + .75;
                    Journey->Send(EGHAction::Charge, 0, Beast);
                    return Wait(*Journey, Journey->Send(EGHAction::ReleaseCharge), EStep::Fight);
                }
            }

            if (Count != Volleys) return Fail(TEXT("倒地后继续反击"));
            if (Step == EStep::Down)
            {
                const double Elapsed = Now - DownAt;
                if (Elapsed > 9.5) return Fail(TEXT("超过刷新时限"));
                if (Beast->Encounter() == Generation)
                {
                    if (Beast->Health() || Beast->Phase() != Phase::Down) return Fail(TEXT("旧遭遇提前复活"));
                    if (Elapsed > 1. && Fighter->Health() != 100 - 10 * Volleys)
                        return Fail(TEXT("反击次数与参战者失血不符"));
                    return false;
                }
                // 两次复制到达时间有抖动，精确八秒边界另由服务端状态树测试覆盖。
                if (Elapsed < 7.4) return Fail(TEXT("倒地不足八秒即刷新"));
                RefreshSeconds = Elapsed;
                Step = EStep::Respawn;
            }
            if (Beast->Encounter() != Generation + 1 || Beast->Health() != 120 ||
                Fighter->Health() != 100 - 10 * Volleys)
                return Fail(TEXT("刷新代次或生命不符"));
            if (bAttacker && (Journal.Quest.Get(5001).Stage != EGHQuest::Ready || Journal.Loot.Pending != 1))
                return Fail(TEXT("参战者击败奖励错误"));
            if (Step == EStep::Respawn)
            {
                if (Beast->Phase() == Phase::Idle) return false;
                if (Beast->Phase() != Phase::Alert) return Fail(TEXT("刷新后仍有仇恨"));
                // 旁观者上一条是召唤请求，没有攻击者与目标。两端均重建完整按压，只故意过期 Encounter。
                const auto* State = World->GetGameState<AGHGalaxyGameState>();
                if (!State) return Fail(TEXT("游戏状态失效"));
                Pending = FGHJourneyRequest{};
                Pending.Id = Journey->LastRequest().Id + 1;
                Pending.Action = EGHAction::Charge;
                Pending.Motion.Fighter = Local;
                Pending.Motion.Life = Local->Actions().Life();
                Pending.Motion.Target = Beast;
                Pending.Building = State->Planet().Structures().Revision();
                Pending.PriceVersion = GH::Offers::QuoteVersion(Pending.Action,World);
                Pending.Journal = Journal.Revision;
                Pending.Inventory = Bag.Revision;
                Pending.Layout = Bag.Layout.Version;
                Pending.Resource = Journal.Camp->Revision;
                Pending.Motion.Encounter = Generation;
                Journey->ServerAct(Pending);
                Step = EStep::Rejected;
                return false;
            }
            if (Beast->Phase() != Phase::Alert) return Fail(TEXT("旧遭遇攻击改变了警戒状态"));
            UE_LOG(LogTemp, Display, TEXT("NetworkBeastAI OK first=%d hits=%d counters=%d health=%d/%d encounter=%d refresh=%.2f"),
                bAttacker, Hits, Volleys, Fighter->Health(), Spectator->Health(), Beast->Encounter(), RefreshSeconds);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBeastNetworkTest, "GalaxyHaven.Network.BeastAI",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBeastNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::BeastTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
