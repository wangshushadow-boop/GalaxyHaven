#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/GHPoseTypes.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHSlateTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHClimbNetworkTest, "GalaxyHaven.Network.Climb",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHClimbNetworkTest::RunTest(const FString&)
{
    using namespace GH::SlateTests;
    using namespace GH::Building;
    enum class EStep { Ready, Hold, Second, Apex, Third, Land, Build, Climb, Hang, Kick, Drop, Retry, Ascend, Boost, Over };
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Again = 0.;
        double Radius = 0., Jump = 0., Rise = 0., Outward = 0., Boost = 0., Clearance = -500.;
        int32 Operation = 0;
        EStep Step = EStep::Ready;
        TWeakObjectPtr<AGHPlanetCharacter> Climber;
        EVisibilityBasedAnimTickOption Visibility{};
        bool bPose = false;

        ~FRun()
        {
            if (Climber.IsValid()) Climber->GetMesh()->VisibilityBasedAnimTickOption = Visibility;
        }

        void Observe(const AActor& Actor, const GH::Animation::FPoseInput&, const GH::Animation::FPoseTrace& Trace)
        {
            if (&Actor == Climber.Get() && Trace.Plan.Base == GH::Animation::EBase::Climb &&
                Trace.Clip == TEXT("ProceduralClimb")) bPose = true;
        }
    };
    const auto Run = MakeShared<FRun>();
    GH::Animation::OnPose().AddSP(Run,&FRun::Observe);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        const auto Fail = [&](const TCHAR* Reason)
        {
            SendWalkKey(EKeys::SpaceBar,false);
            SendWalkKey(EKeys::W,false);
            AddError(FString::Printf(TEXT("攀爬步骤 %d %s，跳高=%.1f 悬停=%.1f 离墙速度=%.1f 上冲速度=%.1f 越顶=%.1f"),
                int32(Run->Step),Reason,Run->Jump,Run->Rise,Run->Outward,Run->Boost,Run->Clearance));
            return true;
        };
        if (Now-Run->Start > 40.) return Fail(TEXT("双端动作超时"));
        auto* World = GEngine->GameViewport->GetWorld();
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const auto View = PlanetView();
        if (!State || !Local || !Local->GetPlayerState() || Local->GetLocalRole()!=ROLE_AutonomousProxy ||
            !View || !View->HasKeyboardFocus() || !View->IsMouseLook()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole()==ROLE_SimulatedProxy) Other = P;
        if (!Other || !Other->GetPlayerState()) return false;
        const bool bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
        auto* Pawn = bDriver ? Local : Other;
        const auto* Move = Pawn->GetCharacterMovement();
        const auto& Coordinates = State->Planet().Frame();
        const double RadiusCm = FVector::Dist(Pawn->GetActorLocation(), Coordinates.CenterCm);
        const FVector Up = Coordinates.UpAt(Pawn->GetActorLocation());
        const double Speed = Pawn->GetVelocity().Dot(Up);
        const bool bGround = Move->IsMovingOnGround();
        const bool bClimbing = Pawn->GetTraversal()==EGHTraversal::Climb;
        const auto& Parts = State->Planet().Structures().Pieces();
        if (Run->Step==EStep::Ready)
        {
            // 观察者先蹲下报到，确保双方都能从静止落点开始采样。
            if (!bGround || !Local->GetCharacterMovement()->IsMovingOnGround() || (bDriver && !Other->bIsCrouched))
                return false;
            Run->Radius = RadiusCm;
            Run->Climber = Pawn;
            Run->Visibility = Pawn->GetMesh()->VisibilityBasedAnimTickOption;
            Pawn->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            if (bDriver) SendWalkKey(EKeys::SpaceBar,true);
            else
            {
                SendWalkKey(EKeys::C,true);
                SendWalkKey(EKeys::C,false);
            }
            Run->Step = bDriver ? EStep::Hold : EStep::Land;
            return false;
        }
        const double Height = RadiusCm-Run->Radius;
        if (Run->Step<=EStep::Land)
        {
            Run->Jump = FMath::Max(Run->Jump,Height);
            if (bClimbing || Run->Jump>265.) return Fail(TEXT("空地额外起跳或攀爬"));
        }
        if (Run->Step>EStep::Climb && (Parts.IsEmpty() || !Parts[0].Active())) return Fail(TEXT("柱体未同步"));
        const FVector Post = Parts.IsEmpty() ? FVector::ZeroVector :
            Parts[0].Pose().InverseTransformPosition(Pawn->GetActorLocation());
        switch (Run->Step)
        {
        case EStep::Hold:
            if (Pawn->JumpCurrentCount>1) return Fail(TEXT("长按触发二段跳"));
            if (!Move->IsFalling() || Speed>=0.) return false;
            SendWalkKey(EKeys::SpaceBar,false);
            Run->Step = EStep::Second;
            break;
        case EStep::Second:
            if (Speed> -65.) return false;
            SendWalkKey(EKeys::SpaceBar,true);
            Run->Step = EStep::Apex;
            break;
        case EStep::Apex:
            if (bGround) return Fail(TEXT("二段跳未起跳"));
            if (Pawn->JumpCurrentCount!=2 || Speed>=0.) return false;
            SendWalkKey(EKeys::SpaceBar,false);
            Run->Step = EStep::Third;
            break;
        case EStep::Third:
            if (Speed> -65.) return false;
            SendWalkKey(EKeys::SpaceBar,true);
            Run->Step = EStep::Land;
            break;
        case EStep::Land:
        {
            if (bDriver && (Pawn->JumpCurrentCount>2 || Speed>150.)) return Fail(TEXT("允许空中第三跳"));
            if (!bGround || Run->Jump<160.) return false;
            if (!bDriver)
            {
                Run->Step = EStep::Climb;
                return false;
            }
            SendWalkKey(EKeys::SpaceBar,false);
            if (Pawn->JumpCurrentCount) return Fail(TEXT("落地后跳跃次数未恢复"));
            // 由专服审批一根正对行进方向的四米方材，双方只使用实际同步的碰撞。
            const FQuat Facing = FRotationMatrix::MakeFromZX(Up,View->BuildCamera().Forward()).ToQuat();
            FGHBuildRequest Intent, Request;
            Intent.Spec.Material = 1;
            Intent.Spec.Shape = EGHShape::Rod4;
            Intent.Eye = Pawn->GetActorLocation()+Facing.GetAxisX()*240.+Up*200.;
            Intent.Aim = -Up;
            FConstructionPlan Plan;
            if (Pawn->Construction().PreviewStock(Intent,Plan,Request,nullptr,nullptr,&Facing)!=EPlacement::Ready)
                return Fail(TEXT("未能预览竖直方材"));
            Run->Operation = Pawn->Construction().SubmitBuild(Request);
            if (!Run->Operation) return Fail(TEXT("未能提交施工请求"));
            Run->Step = EStep::Build;
            break;
        }
        case EStep::Build:
        {
            const auto& Reply = Pawn->Construction().GetBuildReply();
            if (Reply.Operation!=Run->Operation) return false;
            if (Reply.Result!=EPlacement::Ready) return Fail(TEXT("专服拒绝施工"));
            if (Parts.IsEmpty() || !Parts[0].Active()) return false;
            SendWalkKey(EKeys::W,true);
            Run->Step = EStep::Climb;
            break;
        }
        case EStep::Climb:
        case EStep::Ascend:
            if (!bClimbing || Speed<100. || Height<(bDriver ? 100. : 35.)) return false;
            if (Pawn->Actions().Allows(EGHMotion::Strike) || Pawn->Actions().Allows(EGHMotion::Tool) ||
                (bDriver && Pawn->JumpCurrentCount)) return Fail(TEXT("自动攀爬期间动作互斥或跳数错误"));
            if (Run->Step==EStep::Ascend)
            {
                if (bDriver) SendWalkKey(EKeys::SpaceBar,true);
                Run->Step = EStep::Boost;
                break;
            }
            // 在一米左右松开前进，给观察端留出完整的悬停采样时间，也让蹬墙落点靠近起点。
            if (bDriver) SendWalkKey(EKeys::W,false);
            Run->Step = EStep::Hang;
            break;
        case EStep::Hang:
            if (!Run->Again)
            {
                if (!bClimbing || FMath::Abs(Speed)>25.) return false;
                Run->Rise = Height;
                Run->Again = Now+(bDriver ? .65 : .15);
            }
            if (!bClimbing || FMath::Abs(Height-Run->Rise)>8. || Height<70.)
                return Fail(TEXT("松开前进未停在墙上"));
            if (Now<Run->Again) return false;
            if (bDriver) SendWalkKey(EKeys::SpaceBar,true);
            Run->Step = EStep::Kick;
            break;
        case EStep::Kick:
            Run->Outward = FMath::Max(Run->Outward,-Pawn->GetVelocity().Dot(Parts[0].Pose().GetUnitAxis(EAxis::X)));
            if (bClimbing || Post.X> -85.) return false;
            if (Run->Outward<180.) return Fail(TEXT("未向外蹬离柱体"));
            if (bDriver) SendWalkKey(EKeys::SpaceBar,false);
            Run->Step = EStep::Drop;
            break;
        case EStep::Drop:
            if (!bGround) return false;
            if (bClimbing || Height>45. || Post.X> -120.) return Fail(TEXT("向外蹬墙未离开柱体落地"));
            Run->Again = Now+.4;
            Run->Step = bDriver ? EStep::Retry : EStep::Ascend;
            break;
        case EStep::Retry:
            if (Now<Run->Again) return false;
            SendWalkKey(EKeys::W,true);
            Run->Step = EStep::Ascend;
            break;
        case EStep::Boost:
            // 不依赖两端在同一帧看到起跳。先记上冲峰值，再确认恢复普通爬速。
            Run->Boost = FMath::Max(Run->Boost,Speed);
            if (!bClimbing || Height<240. || Speed<100. || Speed>300.) return false;
            if (Run->Boost<325.) return Fail(TEXT("向上跳爬未加速"));
            if (bDriver) SendWalkKey(EKeys::SpaceBar,false);
            Run->Step = EStep::Over;
            break;
        case EStep::Over:
            // 最高点与越过后沿可出现在不同帧，不要求角色站稳在仅 20 厘米宽的柱顶。
            Run->Clearance = FMath::Max(Run->Clearance,Post.Z-Parts[0].Extent().Z-
                Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
            if (bClimbing || Post.X<25.) return false;
            if (!Run->bPose) return Fail(TEXT("未观察到攀爬姿态"));
            if (Run->Clearance< -8.) return Fail(TEXT("未越过柱顶"));
            if (bDriver) SendWalkKey(EKeys::W,false);
            UE_LOG(LogTemp,Display,TEXT("NetworkClimb %s OK jump=%.1f hang=%.1f outward=%.1f boost=%.1f clearance=%.1f"),
                bDriver ? TEXT("local") : TEXT("remote"),Run->Jump,Run->Rise,Run->Outward,Run->Boost,Run->Clearance);
            return true;
        default:
            return Fail(TEXT("无效动作步骤"));
        }
        return false;
    }));
    return true;
}
#endif
