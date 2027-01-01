#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHWildBeast.h"
#include "Tests/ArcheryInput.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHTestTuning.h"

namespace GH::WildArchery
{
    struct FRun
    {
        FAutomationTestBase& Test;
        const bool bPoison;
        explicit FRun(FAutomationTestBase& InTest, bool bInPoison = false) : Test(InTest), bPoison(bInPoison) {}
        PoseTests::FReadyPair Pair;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        TWeakObjectPtr<AGHWildBeast> Beast;
        bool bDriver = false, bAiming = false, bHit = false, bChased = false, bSawSecondDraw = false;
        int32 Released = 0;
        double Started = FPlatformTime::Seconds(), Pressed = 0., FirstRange = 0.;
        int32 TuningRequest = 0, JournalBefore = 0;
        bool bFirstTick = false;
        double DownAt = 0.;

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("%s %s 射手=%d 松弦=%d 首箭距离=%.1f 追击=%d 首跳=%d"),
                bPoison ? TEXT("PoisonArchery") : TEXT("WildArchery"), Why, bDriver, Released, FirstRange, bChased, bFirstTick));
            return true;
        }

        bool CheckPoisonKill(const FGHJournal& Journal, int32 Shots, int32 Arrows, double Now)
        {
            if (!bFirstTick || Released != int32(bDriver)) return Fail(TEXT("未看到单箭直击和第一跳"));
            if (!DownAt) DownAt = Now;
            // 死亡后再观察一整跳，允许角色、背包和个人掉落分批到达。
            const auto& Loot = Journal.Loot;
            const int32 Expected = int32(bDriver);
            if (Loot.Pending > Expected || Journal.Revision > JournalBefore + Expected)
                return Fail(TEXT("重复结算或旁观者误获掉落"));
            if (Now - DownAt < 1.25 || Shots != 1 || Arrows != 30 - Expected ||
                Loot.Pending != Expected || Journal.Revision != JournalBefore + Expected) return false;
            if (bDriver && (Loot.TableId != 7101 || Loot.Version <= 0 || Loot.Amount != 1))
                return Fail(TEXT("毒杀个人掉落不符"));
            UE_LOG(LogTemp, Display, TEXT("NetworkPoisonArchery OK driver=%d shots=1 ticks=2 hp=0 loot=%d arrows=%d"),
                bDriver, Loot.Pending, Arrows);
            return true;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now - Started > 60.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Bag || !Bag->GetSnapshot().Revision ||
                Local->GetLocalRole() != ROLE_AutonomousProxy || World->GetNetMode() != NM_Client) return false;
            const auto* Journal = bPoison ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            if (bPoison && !JournalBefore)
            {
                if (!Journal || !TestTuning::Ready(*PC, Test, TuningRequest,
                    {{EGHParam::BowArrowEffect, 1}, {EGHParam::BowPoisonPower, 20}})) return Test.HasAnyErrors();
                if (Journal->State().Loot.Pending) return Fail(TEXT("开局已有掉落"));
                JournalBefore = Journal->State().Revision;
            }
            if (!Pair.bReady)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Peer->GetLocalRole() != ROLE_SimulatedProxy || !Peer->GetPlayerState()) continue;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
                    if (Pair.Ready(*Local, *Peer, bDriver)) Partner = Peer;
                    break;
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("搭档离开"));
            // 观察端先换装。射手看到确认后才按 U，让专服在两端就绪后放出移动目标。
            if (Local->HeldItem() != EGHHeldItem::Bow)
            {
                if (bDriver && Peer->HeldItem() != EGHHeldItem::Bow) return false;
                if (Bag->ArrowCount() != 30 || !Tap(EKeys::U) || Local->HeldItem() != EGHHeldItem::Bow)
                    return Fail(TEXT("初始箭数或 U 键装备错误"));
                return false;
            }
            if (!Beast.IsValid())
            {
                if (Beast.IsStale()) return Fail(TEXT("目标提前销毁"));
                for (auto* Wild : TActorRange<AGHWildBeast>(World))
                    if (Wild->GetNumber() == 1) Beast = Wild;
                return false;
            }
            auto* Driver = bDriver ? Local : Peer;
            const auto& Ranged = *Driver->Ranged();
            const auto* Wild = Beast.Get();
            const int32 Hp = Wild->Health();
            const FVector Target = Wild->GetActorLocation();
            const double Range = FVector::Dist(Driver->GetActorLocation(), Target);
            if (!bDriver && (Bag->ArrowCount() != 30 || Local->Ranged()->BowShots()))
                return Fail(TEXT("误扣观察端弹药"));
            const int32 ShotLimit = bPoison ? 1 : 2;
            if (Ranged.BowShots() > ShotLimit || Wild->Encounter() != 1) return Fail(TEXT("重复发射或遭遇已切换"));
            if (DownAt && (Hp || Wild->Phase() != EGHWildPhase::Down)) return Fail(TEXT("毒杀后状态回退"));
            if (Hp == 80)
            {
                if (bHit) return Fail(TEXT("第二箭到达前回满血"));
                if (Ranged.DrawingBow() && Ranged.BowCharge() > .5f) FirstRange = Range;
            }
            else if (Hp == 40)
            {
                if (bFirstTick) return Fail(TEXT("毒跳后血量回退"));
                if (FirstRange <= 1600.) return Fail(TEXT("未看到十六米外拉弓"));
                bHit = true;
                bChased |= Wild->Phase() == EGHWildPhase::Chase && Wild->Target() == Driver &&
                    Range < FirstRange - 80.;
                bSawSecondDraw |= Ranged.BowShots() == 1 && Ranged.DrawingBow() && Ranged.BowCharge() > .5f;
            }
            else if (bPoison && Hp == 20)
            {
                if (!bHit) return Fail(TEXT("第一跳前未观察到直击"));
                bFirstTick = true;
            }
            else if (Hp == 0)
            {
                if (bPoison)
                {
                    if (!Journal || Wild->Phase() != EGHWildPhase::Down) return false;
                    return CheckPoisonKill(Journal->State(), Ranged.BowShots(), Bag->ArrowCount(), Now);
                }
                if (Ranged.BowShots() < 2 || Wild->Phase() != EGHWildPhase::Down ||
                    Bag->ArrowCount() != (bDriver ? 28 : 30)) return false;
                if (!bChased || !bSawSecondDraw || Released != (bDriver ? 2 : 0))
                    return Fail(TEXT("未观察到完整追击和两次拉弓"));
                UE_LOG(LogTemp, Display, TEXT("NetworkWildArchery OK driver=%d shots=2 hp=0 range_cm=%.1f arrows=%d"),
                    bDriver, FirstRange, Bag->ArrowCount());
                return true;
            }
            else return Fail(TEXT("满蓄伤害错误"));

            if (!bDriver || Released == ShotLimit) return false;
            if (!bAiming)
            {
                bAiming = Mouse(EKeys::RightMouseButton, true);
                return !bAiming && Fail(TEXT("右键瞄准失败"));
            }
            // 每帧跟随客户端看到的目标，只用鼠标修正镜头，射向由地表操作自行求出。
            const bool OnTarget = Aim(*PC, Target, 6.);
            if (!Pressed)
            {
                if (!OnTarget || !Ranged.ArrowReady() || (Released && !bChased)) return false;
                if (!Mouse(EKeys::LeftMouseButton, true) || !Ranged.DrawingBow()) return Fail(TEXT("左键拉弓失败"));
                Pressed = Now;
                return false;
            }
            if (!Ranged.DrawingBow()) return Fail(TEXT("拉弓中途取消"));
            if (Now - Pressed < 1.1 || Ranged.BowCharge() < 1.f || !OnTarget || !ClearShot(*Local, *Wild)) return false;
            if (!Released && Range <= 1600.) return Fail(TEXT("首箭未从远处发射"));
            if (!Mouse(EKeys::LeftMouseButton, false) || Ranged.DrawingBow()) return Fail(TEXT("左键松弦失败"));
            ++Released;
            UE_LOG(LogTemp, Display, TEXT("WildArchery release=%d range_cm=%.1f hp=%d"), Released, Range, Hp);
            Pressed = 0.;
            if (Released == ShotLimit) Mouse(EKeys::RightMouseButton, false);
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildArcheryTest, "GalaxyHaven.Network.WildArchery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWildArcheryTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::WildArchery::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPoisonArcheryTest, "GalaxyHaven.Network.PoisonArchery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPoisonArcheryTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::WildArchery::FRun>(*this, true);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
