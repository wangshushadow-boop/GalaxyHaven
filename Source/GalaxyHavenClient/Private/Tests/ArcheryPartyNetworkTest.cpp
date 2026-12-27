#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHArrow.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Journey/GHQuestCatalog.h"
#include "Misc/AutomationTest.h"
#include "Tests/ArcheryInput.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"

namespace GH::ArcheryParty
{
    enum class EStep { Meet, Accept, Equip, Summon, Aim, Move, Stop, Fight, Loot };

    // 营地请求只负责接单、召唤和领奖。弓箭全程经过地表视图的键鼠输入与相机准星。
    struct FRun
    {
        FAutomationTestBase& Test;
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        PoseTests::FReadyPair Pair;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        EStep Step = EStep::Meet;
        bool bFirst = false, bSawDraw = false, bCaptured = false;
        int32 Pending = 0, Shots = 0, Loot = 0;
        int32 AwaitingHitAtHp = 0;
        int32 Sidesteps = 0;
        double Released = 0.;
        FVector Stand;
        double Started = FPlatformTime::Seconds(), Pressed = 0., Focused = 0.;

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("ArcheryParty %s 甲=%d 阶段=%d 发射=%d"), Why, bFirst, int32(Step), Shots));
            return true;
        }

        bool Wait(int32 RequestId, EStep Next)
        {
            Pending = RequestId;
            Step = Next;
            return !Pending && Fail(TEXT("营地指令未发出"));
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now - Started > 75.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Journal || !Bag || !Bag->GetSnapshot().Revision ||
                Local->GetLocalRole() != ROLE_AutonomousProxy || World->GetNetMode() != NM_Client) return false;
            if (Step == EStep::Meet)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Peer->GetLocalRole() != ROLE_SimulatedProxy || !Peer->GetPlayerState()) continue;
                    bFirst = Local->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
                    if (!Pair.Ready(*Local, *Peer, bFirst)) return false;
                    Partner = Peer;
                    return Wait(Journal->Send(EGHAction::Open), EStep::Accept);
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("搭档离开"));
            const auto& State = Journal->State();
            if (Pending)
            {
                const auto& Reply = Journal->Last();
                if (Pending != Reply.Id || State.Revision < Reply.Revision ||
                    Bag->GetSnapshot().Revision < Reply.Inventory) return false;
                if (Reply.Result != EGHResult::Success)
                    return Fail(*FString::Printf(TEXT("营地操作 %d 被拒，结果 %d"), int32(Reply.Action), int32(Reply.Result)));
                Pending = 0;
            }
            const auto* Camp = State.Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step == EStep::Accept)
                return Wait(Journal->SendDefinition(EGHAction::Accept, Quests::DefaultQuest), EStep::Equip);
            if (Step == EStep::Equip)
            {
                if (bFirst && Peer->HeldItem() != EGHHeldItem::Bow) return false;
                if (State.Quest.Stage != EGHQuest::Active || !Tap(EKeys::U) || Local->HeldItem() != EGHHeldItem::Bow)
                    return Fail(TEXT("接单后按 U 持弓失败"));
                Step = EStep::Summon;
                return false;
            }
            if (Step == EStep::Summon)
            {
                if (Peer->HeldItem() != EGHHeldItem::Bow) return false;
                Step = EStep::Aim;
                return bFirst && Wait(Journal->Send(EGHAction::Hunt), EStep::Aim);
            }
            const auto* Beast = Camp->Beast.Get();
            if (!IsValid(Beast)) return false;
            const FVector Target = Beast->GetActorLocation();
            // 跟随相机决定移动方向。先转向靶子，再横移到摊位外侧。
            if (Step == EStep::Aim)
            {
                if (!Mouse(EKeys::RightMouseButton,true)) return Fail(TEXT("未进入过肩瞄准"));
                Step = EStep::Move;
                return false;
            }
            if (Step == EStep::Move)
            {
                if (!Aim(*PC,Target)) return false;
                Stand = Local->GetActorLocation();
                if (!Key(EKeys::D,true)) return Fail(TEXT("未收到横移输入"));
                Step = EStep::Stop;
                return false;
            }
            if (Step == EStep::Stop)
            {
                const FVector Right = Local->GetActorUpVector().Cross(Target-Stand).GetSafeNormal();
                const double Lateral = Right.Dot(Local->GetActorLocation()-Stand);
                if (Lateral < (Sidesteps ? 65. : 190.)) return false;
                Key(EKeys::D,false);
                const double Range = FVector::Distance(Local->GetActorLocation(), Target);
                UE_LOG(LogTemp, Display, TEXT("ArcheryParty first=%d range_cm=%.1f lateral_cm=%.1f"), bFirst, Range, Lateral);
                if (Range <= 1500. || Beast->CanReach(*Local)) return Fail(TEXT("横移后仍在近战范围"));
                Step = EStep::Fight;
                return false;
            }
            if (Step == EStep::Loot)
            {
                if (State.Loot.Pending || Bag->GetSnapshot().Quantity(Inventory::Metal) != Loot)
                    return Fail(TEXT("领取的个人战利品不一致"));
                UE_LOG(LogTemp, Display, TEXT("NetworkArcheryParty OK first=%d shots=3 loot=1 metal=%d hp=%d"),
                    bFirst, Loot, Local->Health());
                return true;
            }

            const auto& Ranged = Local->Ranged();
            bSawDraw |= Peer->Ranged().DrawingBow() && Peer->Ranged().BowCharge() > .3f;
            const int32 Hp = Beast->Health();
            // 未命中时双方都在等待生命变化，无需耗尽整场超时。
            if (AwaitingHitAtHp && Hp < AwaitingHitAtHp) AwaitingHitAtHp = 0;
            if (AwaitingHitAtHp && Now - Released > 5.)
                return Fail(*FString::Printf(TEXT("松弦后目标生命未下降 hp=%d 弹药=%d"), Hp, Bag->ArrowCount()));
            if (!Hp)
            {
                if (!State.Loot.Pending || Ranged.BowShots() + Peer->Ranged().BowShots() < 3 ||
                    Bag->ArrowCount() > 30 - Shots) return false;
                if (!bSawDraw || Local->Health() >= 100 || Peer->Health() >= 100 ||
                    Shots != (bFirst ? 2 : 1) || Ranged.BowShots() != Shots || Peer->Ranged().BowShots() != 3 - Shots ||
                    Bag->ArrowCount() != 30 - Shots || State.Loot.Pending != 1 || State.Quest.Stage != EGHQuest::Ready ||
                    State.Quest.Progress != 1 || State.Loot.Material != Inventory::Metal ||
                    State.Loot.Amount < 1 || State.Loot.Amount > 3)
                    return Fail(TEXT("协同射击、反击、弹药或奖励不一致"));
                Loot = State.Loot.Amount;
                Mouse(EKeys::RightMouseButton, false);
                return Wait(Journal->Send(EGHAction::Loot), EStep::Loot);
            }

            // 以双方都能看到的生命作为轮次屏障。甲、乙、甲各射一箭，第三箭前必须都受过反击。
            const bool OnTarget = Aim(*PC, Target, 6.);
            // 准星对准时弓口仍可能被摊位或坡面遮挡。用客户端的出箭方向预检，仍由专服结算实箭。
            const auto ClearShot = [&]
            {
                double Distance;
                const FVector Origin = Ranged.ShotOrigin();
                const FVector Direction = Ranged.BowPoseDirection().GetSafeNormal();
                const auto* Hit = GH::Archery::Trace(*Local, Origin, Direction,
                    GH::Debug::Read(World, EGHParam::BowRange), GH::Debug::Read(World, EGHParam::BowRadius), Distance);
                if (Hit == Beast) return true;
                UE_LOG(LogTemp, Display, TEXT("ArcheryParty blocked first=%d range=%.1f stop=%.1f miss=%.1f"),
                    bFirst, FVector::Dist(Origin, Target), Distance, (Target-Origin).Cross(Direction).Size());
                return false;
            };
            if (Hp != 120 && Hp != 80 && Hp != 40) return Fail(TEXT("满蓄未按四十点结算"));
            if (Pressed)
            {
                if (!Ranged.DrawingBow()) return Fail(TEXT("拉弓意外中止"));
                if (!bCaptured && OnTarget && Ranged.BowCharge() >= 1.f)
                {
                    PoseTests::CaptureFrame(TEXT("PartyDraw"), true);
                    bCaptured = true;
                }
                if (Now - Pressed < 1.1 || !OnTarget || Ranged.BowCharge() < 1.f) return false;
                if (!ClearShot()) return Fail(TEXT("松弦前出箭路径被遮挡"));
                UE_LOG(LogTemp, Display, TEXT("ArcheryParty release first=%d target_hp=%d counters=%d"),
                    bFirst, Hp, Beast->Counterattacks());
                if (!Mouse(EKeys::LeftMouseButton, false) || Ranged.DrawingBow()) return Fail(TEXT("松弦失败"));
                AwaitingHitAtHp = Hp;
                Released = Now;
                ++Shots;
                Pressed = 0.;
                return false;
            }
            const int32 Round = (120 - Hp) / 40;
            if (bFirst != (Round % 2 == 0) || Shots != Round / 2) return false;
            if (Hp == 40 && (Local->Health() >= 100 || Peer->Health() >= 100)) return false;
            if (!OnTarget || !Ranged.ArrowReady()) Focused = 0.;
            else if (!Focused) Focused = Now;
            else if (Now - Focused > .25)
            {
                if (!ClearShot())
                {
                    if (++Sidesteps > 4 || !Key(EKeys::D,true)) return Fail(TEXT("横移后仍无法取得射界"));
                    Stand = Local->GetActorLocation();
                    Step = EStep::Stop;
                    Focused = 0.;
                    return false;
                }
                if (!Mouse(EKeys::LeftMouseButton, true) || !Ranged.DrawingBow()) return Fail(TEXT("左键拉弓失败"));
                Pressed = Now;
                Focused = 0.;
            }
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArcheryPartyTest, "GalaxyHaven.Network.ArcheryParty",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHArcheryPartyTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::ArcheryParty::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
