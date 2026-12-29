#include "Planet/GHWildBeast.h"
#include "Combat/GHMeleeContact.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"

namespace GH::WildCombatTests
{
    using P = EGHWildPhase;
    struct FRun
    {
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        const double Start = FPlatformTime::Seconds();
        TWeakObjectPtr<AGHWildBeast> Seen;
        TWeakObjectPtr<AGHPlanetCharacter> Victim;
        int32 Hits = 0;
        int32 Pending = 0;
        int32 DownHp = 0;
        double Next = 0.;
        double DownAt = 0.;
        bool bChase = false;
        bool bWarned = false;
        bool bBitten = false;
        bool bReplayed = false;
        bool bStale = false;

        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("野怪战斗 %s 追击=%d 预警=%d 扑咬=%d 出手=%d 请求=%d"),
                Reason, bChase, bWarned, bBitten, Hits, Pending));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Start > 75.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            if (!Local || !Journal || World->GetNetMode() != NM_Client) return false;
            const auto& State = Journal->State();
            if (State.Camp || State.Loot.Pending > 1 || State.Quest.Get(5001).Progress) return Fail(TEXT("意外触发营地、任务或重复奖励"));
            if (!Seen.IsValid())
                for (auto* Beast : TActorRange<AGHWildBeast>(World))
                    if (Beast->GetNumber() == 1) Seen = Beast;
            auto* Beast = Seen.Get();
            if (!Beast) return false;
            const double Now = World->GetTimeSeconds();
            if (Beast->Phase() == P::Chase && Beast->Target() && Beast->Encounter() == 1)
            {
                Victim = Beast->Target();
                bChase |= FVector::Dist(Beast->GetActorLocation(), Victim->GetActorLocation()) > 300.;
            }
            if (!Victim.IsValid()) return false;
            const bool bFighter = Local == Victim.Get();
            if (!bFighter && Local->Health() != 100) return Fail(TEXT("误伤旁观者"));
            if (Pending)
            {
                const auto& Reply = Journal->Last();
                if (Reply.Id != Pending) return false;
                if (Reply.Result != (bStale ? EGHResult::Stale : EGHResult::Success))
                    return Fail(TEXT("攻击回执不符"));
                if (Hits == 1 && !bReplayed)
                {
                    bReplayed = true;
                    Journal->ServerAct(Journal->LastRequest());
                    return false;
                }
                if (Hits == 1 && !Reply.bReplay) return false;
                Pending = 0;
            }
            if (!DownAt)
            {
                if (Beast->Phase() == P::Windup) bWarned = true;
                if (Beast->Phase() == P::Recover && Victim->Health() < 100) bBitten = true;
                if (Beast->Phase() == P::Down)
                {
                    if (!bChase || !bWarned || !bBitten || Beast->Health() || Beast->Target() ||
                        (bFighter && Hits != 4)) return Fail(TEXT("追击或击杀状态不符"));
                    DownAt = Now;
                    return false;
                }
                if (!bFighter || !bBitten || Now < Next || Hits >= 4) return false;
                if (!Approach.Ready(*Local,*Beast)) return false;
                if (GH::Melee::SelectTarget(*Local) != Beast || Beast->Health() != 80 - 20 * Hits)
                    return Fail(TEXT("选中目标错误或发生重复伤害"));
                if (!Journal->Send(EGHAction::Charge, 0, Beast)) return Fail(TEXT("无法按下"));
                Pending = Journal->Send(EGHAction::ReleaseCharge);
                Next = Now + .8;
                ++Hits;
                return false;
            }
            // 角色和野怪使用不同的复制通道，给最后一次扑咬和击杀留出到达时间差。
            if (Now - DownAt < .5) return false;
            if (!DownHp) DownHp = Victim->Health();
            if (Victim->Health() != DownHp || DownHp <= 0) return Fail(TEXT("击杀后仍有伤害"));
            if (Beast->Encounter() == 1)
            {
                if (Beast->Health() || Beast->Phase() != P::Down) return Fail(TEXT("倒地状态回退"));
                return false;
            }
            if (Now - DownAt < 11. || Beast->Encounter() != 2 || Beast->MonsterId() != 6101 ||
                Beast->HealthLimit() != 80 || Beast->Health() != Beast->HealthLimit())
                return Fail(TEXT("刷新时间、代次或生命值错误"));
            if (State.Loot.Pending != int32(bFighter) || (bFighter && (State.Loot.TableId != 7101 ||
                State.Loot.Version <= 0 || State.Loot.Amount != 1 ||
                (State.Loot.Material != Inventory::Wood && State.Loot.Material != Inventory::Stone))))
                return Fail(TEXT("野兽掉落与击杀者或掉落表不符"));
            if (bFighter && !bStale)
            {
                auto Old = Journal->LastRequest();
                Old.Action = EGHAction::Charge;
                Old.Motion.ChargeId = 0;
                Pending = ++Old.Id;
                bStale = true;
                Journal->ServerAct(Old);
                return false;
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkWildCombat OK attacker=%d hits=%d hp=%d generation=%d"),
                bFighter, Hits, DownHp, Beast->Encounter());
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildCombatNetworkTest, "GalaxyHaven.Network.WildCombat",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWildCombatNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::WildCombatTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
