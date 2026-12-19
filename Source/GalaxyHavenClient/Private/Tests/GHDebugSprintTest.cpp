#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebugInspect.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugSprintTest, "GalaxyHaven.Network.DebugSprint",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

namespace GH::DebugSprint
{
    // 观察端用蹲下和起立回报看见的真实移动，避免依赖两台客户端的启动顺序。
    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        double Started = FPlatformTime::Seconds();
        double Changed = 0., Before = 0., After = 0.;
        int32 Phase = 0, Samples = 0, Request = 0, BaselineCorrections = 0;
        bool bWriter = false, bUpdatedDuringRoll = false;
        float FirstPhase = 0.f, LastPhase = 0.f;
        TWeakObjectPtr<AGHPlanetCharacter> Local;
        FVector Direction = FVector::ZeroVector;

        void Release()
        {
            if (!Local.IsValid()) return;
            Local->SetSprinting(false);
            Local->RequestRoll(false);
            Local->UnCrouch();
        }

        bool Fail(const TCHAR* Reason)
        {
            Release();
            Test.AddError(FString::Printf(TEXT("DebugSprint %s writer=%d phase=%d before=%.2f after=%.2f"),
                Reason, bWriter, Phase, Before, After));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 70.) return Fail(TEXT("等待移动或同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Service = PC ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Service || !Service->SessionId() || !Pawn || !Pawn->IsLocallyControlled()) return false;
            AGHPlanetCharacter* Peer = nullptr;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy) Peer = Other;
            if (!Peer) return false;
            Local = Pawn;
            bWriter = Service->CanWrite();
            auto* Driver = bWriter ? Pawn : Peer;
            auto* Store = Service->Tuning();
            const double Now = World->GetTimeSeconds();
            const auto Up = (Driver->GetActorLocation() - Planet::HomeCenter).GetSafeNormal();
            const double Speed = FVector::VectorPlaneProject(Driver->GetVelocity(), Up).Size();
            const auto Revision = Store->Revision(EGHParam::Sprint);
            float Progress = 0.f;
            const bool bRoll = Driver->GetTraversal(&Progress) == EGHTraversal::Roll;
            const auto Duration = Driver->GetTraversalDuration();
            if (Request && Service->Last().Request == Request && !Service->Last().Ok())
                return Fail(*Service->Last().Detail);

            if (!Phase)
            {
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (!bWriter) Pawn->Crouch();
                else if (!Peer->bIsCrouched) return false;
                Direction = Pawn->GetActorForwardVector();
                Changed = Now;
                ++Phase;
                return false;
            }
            if (Now - Changed > 12.) return Fail(TEXT("本步未收敛"));
            if (bWriter && Phase <= 2)
            {
                Pawn->SetSprinting(true);
                Pawn->AddMovementInput(FVector::VectorPlaneProject(Direction, Up).GetSafeNormal());
            }
            switch (Phase)
            {
            case 1:
                if (Revision != 0 || Speed < 675. || Speed > 725.) return false;
                Before = Speed;
                if (++Samples < 5 || (bWriter && Peer->bIsCrouched)) return false;
                if (bWriter)
                {
                    if (Pawn->GetCharacterMovement()->GetMaxSpeed() != 700.f) return Fail(TEXT("原限速不符"));
                    BaselineCorrections = Debug::Sample(*PC).Corrections;
                    Request = Service->Submit({{EGHParam::Sprint,760}});
                    if (!Request) return Fail(TEXT("未提交快跑速度"));
                }
                else Pawn->UnCrouch();
                break;
            case 2:
                if (Revision != 1 || Speed < 735. || Speed > 785.) return false;
                After = Speed;
                if (++Samples < 5 || (bWriter && !Peer->bIsCrouched)) return false;
                if (!bWriter) Pawn->Crouch();
                else
                {
                    if (Pawn->GetCharacterMovement()->GetMaxSpeed() != 760.f) return Fail(TEXT("新限速未应用"));
                    Pawn->SetSprinting(false);
                }
                break;
            case 3:
                if (bWriter)
                {
                    if (Now - Changed < .25 || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                    Pawn->RequestRoll(true);
                }
                break;
            case 4:
                if (!bRoll) return false;
                if (!FMath::IsNearlyEqual(Duration, .46f)) return Fail(TEXT("第一轮翻滚时长异常"));
                FirstPhase = LastPhase = Progress;
                if (bWriter)
                {
                    Request = Service->Submit({{EGHParam::MoveRollMs,700}});
                    if (!Request) return Fail(TEXT("未提交翻滚时长"));
                }
                break;
            case 5:
                if (bRoll)
                {
                    if (!FMath::IsNearlyEqual(Duration, .46f)) return Fail(TEXT("旧动作在进行中切换时长"));
                    LastPhase = Progress;
                    bUpdatedDuringRoll |= Revision == 2;
                    return false;
                }
                if (LastPhase - FirstPhase < .25f) return Fail(TEXT("翻滚相位未推进"));
                if (Revision != 2 || Store->Get(EGHParam::MoveRollMs) != 700.) return false;
                if (bWriter)
                {
                    if (!bUpdatedDuringRoll) return Fail(TEXT("回执晚于翻滚结束，未覆盖动作中改参"));
                    if (Now - Changed < 1.15 || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                    Pawn->RequestRoll(true);
                }
                break;
            case 6:
                if (!bRoll) return false;
                if (!FMath::IsNearlyEqual(Duration, .7f)) return Fail(TEXT("第二轮翻滚未采用新时长"));
                if (Progress >= LastPhase) return Fail(TEXT("连续翻滚未按新起点计时"));
                break;
            default:
                if (bRoll) return false;
                Release();
                const auto Reading = Debug::Sample(*PC);
                UE_LOG(LogTemp, Display, TEXT("NetworkDebugSprint OK writer=%d before=%.2f after=%.2f revision=%d baselineCorrections=%d corrections=%d peakCm=%.2f phase=%.2f..%.2f"),
                    bWriter, Before, After, Revision, BaselineCorrections, Reading.Corrections,
                    Reading.PeakErrorCm, FirstPhase, LastPhase);
                return true;
            }
            Changed = Now;
            Samples = 0;
            ++Phase;
            return false;
        }
    };
}

bool FGHDebugSprintTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::DebugSprint::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
