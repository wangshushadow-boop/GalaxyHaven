#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Planet/GHPlanetFrame.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHSlateTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGaitTest, "GalaxyHaven.Network.Gait",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHGaitTest::RunTest(const FString&)
{
    using namespace GH::SlateTests;
    struct FSample
    {
        int32 Count = 0;
        double Left = 0., Right = 0., Lean = 0., Twist = 0.;

        void Record(const AGHPlanetCharacter& Pawn)
        {
            const auto* Mesh = Pawn.GetMesh();
            const FVector Up = GH::Planet::FrameFor(Pawn.GetWorld()).UpAt(Pawn.GetActorLocation());
            const FVector Fwd = FVector::VectorPlaneProject(Pawn.GetActorForwardVector(),Up).GetSafeNormal();
            const FVector Side = Up.Cross(Fwd);
            const auto At = [&](FName Name) { return Mesh->GetSocketLocation(Name); };
            const FVector Body = At(TEXT("head"))-At(TEXT("pelvis"));
            const FVector Shoulders = At(TEXT("upperarm_r"))-At(TEXT("upperarm_l"));
            const double Feet = (At(TEXT("foot_l"))-At(TEXT("foot_r"))).Dot(Fwd);
            Left = FMath::Max(Left,Feet);
            Right = FMath::Max(Right,-Feet);
            Lean += FMath::RadiansToDegrees(FMath::Atan2(Body.Dot(Side),Body.Dot(Up)));
            Twist += FMath::RadiansToDegrees(FMath::Atan2(Shoulders.Dot(Fwd),Shoulders.Dot(Side)));
            ++Count;
        }
    };
    struct FRun
    {
        double Begin = FPlatformTime::Seconds(), Start = 0.;
        bool Sprint = false, Stopped = false;
        FSample Walk, SprintPose, Peer;
        double FirstMove = 0.;
        bool bStepped = false;
        int32 Frame = 0;
        GH::PoseTests::FReadyPair Pair;
        TWeakObjectPtr<USkeletalMeshComponent> PeerMesh;
        EVisibilityBasedAnimTickOption Visibility{};

        ~FRun()
        {
            if (PeerMesh.IsValid()) PeerMesh->VisibilityBasedAnimTickOption = Visibility;
        }
    };
    auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const auto View = PlanetView();
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const double Now = FPlatformTime::Seconds();
        const auto Stop = []()
        {
            SendWalkKey(EKeys::W,false);
            SendWalkKey(EKeys::LeftShift,false);
        };
        if (Now - Run->Begin > 25.)
        {
            Stop();
            AddError(TEXT("等待步态采样超时"));
            return true;
        }
        if (!Pawn || !View || !View->HasKeyboardFocus() || !Pawn->GetMesh()->GetSkeletalMeshAsset()) return false;
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Peer = P;
        if (!Peer || !Peer->GetMesh()->GetSkeletalMeshAsset()) return false;
        if (!Run->Start)
        {
            if (!Pawn->GetPlayerState() || !Peer->GetPlayerState() ||
                !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
            const bool Leader = Pawn->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
            if (!Run->Pair.Ready(*Pawn,*Peer,Leader)) return false;
            // 对方会走出本机镜头，仍需采样完整左右步，不能只计算入镜时的半步。
            Run->PeerMesh = Peer->GetMesh();
            Run->Visibility = Run->PeerMesh->VisibilityBasedAnimTickOption;
            Run->PeerMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            Run->Start = Now;
            SendWalkKey(EKeys::W,true);
        }
        const double T = Now-Run->Start;
        if (T >= 1.75 && !Run->Sprint)
        {
            SendWalkKey(EKeys::LeftShift,true);
            Run->Sprint = true;
        }
        if (T >= 3.25 && !Run->Stopped)
        {
            Stop();
            Run->Stopped = true;
        }
        // 跨完整步态周期分别检查两脚迈开距离和持续偏转，允许单步自然摆肩。
        const double Speed = Pawn->GetVelocity().Size();
        if (Speed > 5. && !Run->FirstMove) Run->FirstMove = Now;
        if (T < 1.75 && Speed > 460.)
        {
            Run->Walk.Record(*Pawn);
            if (Now-Run->FirstMove < .65 && FMath::Max(Run->Walk.Left,Run->Walk.Right) > 75.)
                Run->bStepped = true;
        }
        if (T > 1.95 && T < 3.25 && Speed > 640.) Run->SprintPose.Record(*Pawn);
        if (Peer->GetVelocity().Size() > 460.)
            Run->Peer.Record(*Peer);
        constexpr double Shots[] = {.32,.75,1.,1.25,2.15,2.4,3.7};
        if (Run->Frame < UE_ARRAY_COUNT(Shots) && T >= Shots[Run->Frame])
        {
            GH::PoseTests::CaptureFrame(*FString::Printf(TEXT("Gait%d"),Run->Frame));
            ++Run->Frame;
        }
        if (T < 3.95) return false;
        const auto Check = [this](const TCHAR* Name, const FSample& S)
        {
            if (!TestTrue(FString(Name)+TEXT("有效步态采样"),S.Count > 5)) return;
            UE_LOG(LogTemp,Display,TEXT("NetworkGait %s n=%d left=%.1f right=%.1f lean=%.2f twist=%.2f"),
                Name,S.Count,S.Left,S.Right,S.Lean/S.Count,S.Twist/S.Count);
            TestTrue(FString(Name)+TEXT("左右脚均迈开"),S.Left > 75. && S.Right > 75.);
            TestTrue(FString(Name)+TEXT("躯干未持续偏斜"),
                FMath::Abs(S.Lean/S.Count) < 2. && FMath::Abs(S.Twist/S.Count) < 6.);
        };
        Check(TEXT("walk"),Run->Walk);
        TestTrue(TEXT("第一次起步就迈开腿"),Run->bStepped);
        Check(TEXT("sprint"),Run->SprintPose);
        Check(TEXT("remote"),Run->Peer);
        TestTrue(TEXT("停步后恢复待机"),Pawn->GetVelocity().IsNearlyZero(1.) &&
            FVector::Dist(Pawn->GetMesh()->GetSocketLocation(TEXT("foot_l")),
                Pawn->GetMesh()->GetSocketLocation(TEXT("foot_r"))) < 55.);
        return true;
    }));
    return true;
}
#endif
