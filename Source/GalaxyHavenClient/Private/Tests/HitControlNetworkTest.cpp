#include "Tests/GHMeleeApproach.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Action/GHActions.h"
#include "Combat/GHImpactRouter.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHWildBeast.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"

namespace GH::HitControlTests
{
    using P = EGHWildPhase;
    enum class EStep { FirstBite, Approach, Tap, Weak, SecondBite, Charge, Release, Interrupt, Push, Resume };

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        TWeakObjectPtr<AGHWildBeast> Wild;
        TWeakObjectPtr<AGHPlanetCharacter> Fighter;
        MeleeTests::FApproach Approach;
        EStep Step = EStep::FirstBite;
        double Started = FPlatformTime::Seconds(), PressAt = 0., Push = 0.;
        int32 FirstHealth = 0, SecondHealth = 0;
        FVector Origin = FVector::ZeroVector, Away = FVector::ZeroVector;
        bool bStrong = false;

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("HitControl %s 步骤=%d 玩家=%d 兽=%d 阶段=%d 距离=%.1f 击退=%.1f"),
                Why,int32(Step),Fighter.IsValid() ? Fighter->Health() : -1,
                Wild.IsValid() ? Wild->Health() : -1,Wild.IsValid() ? int32(Wild->Phase()) : -1,
                Approach.Distance,Push));
            return true;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now-Started > 75.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Local || World->GetNetMode()!=NM_Client) return false;
            if (!Wild.IsValid())
                for (auto* Candidate : TActorRange<AGHWildBeast>(World))
                    if (Candidate->GetNumber()==1) Wild = Candidate;
            const auto* Beast = Wild.Get();
            if (!Beast) return false;
            if (!Fighter.IsValid() && Beast->Phase()==P::Chase && Beast->Target())
            {
                Fighter = Beast->Target();
            }
            if (!Fighter.IsValid()) return false;
            const bool bDriver = Fighter.Get()==Local;
            if (Beast->Encounter()!=1 || !Beast->Health() || !Fighter->Health() || (!bDriver && Local->Health()!=100))
                return Fail(TEXT("非预期击杀、换代或误伤"));
            const auto& Moves = Fighter->Actions();
            const auto& Frame = Moves.AuthorityFrame();
            bStrong |= Frame.Motion==EGHMotion::Heavy && Frame.Tier==uint8(GH::Melee::EStage::Heavy);
            switch (Step)
            {
            case EStep::FirstBite:
                // 先让野怪正常追击和咬中。趁收招接近，以相同的距离对照下一轮预警。
                if (Beast->Phase()!=P::Recover || Fighter->Health()==100) return false;
                FirstHealth = Fighter->Health();
                Step = EStep::Approach;
                return false;
            case EStep::Approach:
                if (bDriver && !Approach.Ready(*Local,*Beast)) return false;
                Step = EStep::Tap;
                return false;
            case EStep::Tap:
                if (Beast->Phase()!=P::Windup) return false;
                if (bDriver && (!Mouse(EKeys::LeftMouseButton,true) || Moves.HeldMs()<0 ||
                    !Mouse(EKeys::LeftMouseButton,false))) return Fail(TEXT("轻点失败"));
                Step = EStep::Weak;
                return false;
            case EStep::Weak:
                if (Beast->Health()==80) return false;
                if (Beast->Health()!=60 || Beast->Phase()!=P::Windup || Beast->StaggerEnd()!=0.)
                    return Fail(TEXT("轻点错误打断了预警"));
                Step = EStep::SecondBite;
                return false;
            case EStep::SecondBite:
                if (Beast->Phase()!=P::Recover || Fighter->Health()==FirstHealth) return false;
                SecondHealth = Fighter->Health();
                if (SecondHealth>=FirstHealth) return Fail(TEXT("预警后未受到第二次反击"));
                // 收招约 1400 ms，在后半段开始蓄力。留足威力余量，避免杀死剩余 60 血的目标。
                PressAt = Now+.74;
                Step = EStep::Charge;
                return false;
            case EStep::Charge:
                if (Now<PressAt) return false;
                if (bDriver && (!Mouse(EKeys::LeftMouseButton,true) || Moves.HeldMs()<0))
                    return Fail(TEXT("蓄力失败"));
                Step = EStep::Release;
                return false;
            case EStep::Release:
                if (Beast->Phase()!=P::Windup || (bDriver && Moves.HeldMs()<730)) return false;
                Origin = Beast->GetActorLocation();
                Away = (Origin-Fighter->GetActorLocation()).GetSafeNormal();
                if (bDriver && !Mouse(EKeys::LeftMouseButton,false)) return Fail(TEXT("重击未松开"));
                Step = EStep::Interrupt;
                return false;
            case EStep::Interrupt:
                if (Beast->Health()==60) return false;
                if (Beast->Health()>15 || Beast->Phase()!=P::Chase || Beast->StaggerEnd()<=0.)
                    return Fail(TEXT("重击未打断预警或硬直未复制"));
                PoseTests::CaptureFrame(TEXT("HitControl"),true);
                Step = EStep::Push;
                return false;
            case EStep::Push:
                Push = FMath::Max(Push,(Beast->GetActorLocation()-Origin).Dot(Away));
                if (Beast->StaggerEnd()>0.)
                {
                    if (Beast->Phase()!=P::Chase) return Fail(TEXT("硬直期间继续进攻"));
                    return false;
                }
                if (Push<40. || Push>125.) return Fail(TEXT("未观察到沿地面向后击退"));
                Step = EStep::Resume;
                return false;
            default: break;
            }
            if (Fighter->Health()!=SecondHealth) return Fail(TEXT("被打断的咬击仍然生效"));
            // 必须看到全新的一轮预警，不能以永远停在 Chase 状态算作通过。
            if (Beast->Phase()!=P::Windup) return false;
            const auto* Router = World->GetSubsystem<UGHImpactRouter>();
            if (!bStrong || !Router || Router->Stats().Hits!=2 ||
                Router->Stats().LocalHits!=(bDriver ? 2 : 0) || Router->Stats().Duplicates)
                return Fail(TEXT("双端命中或重击动作不符"));
            UE_LOG(LogTemp,Display,TEXT("NetworkHitControl OK attacker=%d hits=2 interrupted=1 push=%.1f hp=%d beast=%d"),
                bDriver,Push,Fighter->Health(),Beast->Health());
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHitControlNetworkTest,"GalaxyHaven.Network.HitControl",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHitControlNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::HitControlTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
