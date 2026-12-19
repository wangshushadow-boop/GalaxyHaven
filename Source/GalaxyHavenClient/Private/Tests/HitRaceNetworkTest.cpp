#include "Tests/GHMeleeApproach.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Action/GHActions.h"
#include "Animation/GHAnimLibrary.h"
#include "Components/SkeletalMeshComponent.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHitRaceTest,"GalaxyHaven.Network.HitRace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHitRaceTest::RunTest(const FString&)
{
    struct FRun
    {
        GH::MeleeTests::FApproach Approach;
        GH::PoseTests::FReadyPair Pair;
        bool bFirst = !FParse::Param(FCommandLine::Get(),TEXT("GHHitLateJoin"));
        double Start = FPlatformTime::Seconds(), ReadyAt = 0.;
        enum { Meet, Camp, Walk, Strike, Wait } Step = Meet;
    };
    auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        using namespace GH::ArcheryInput;
        const double Now = FPlatformTime::Seconds();
        if (Now-Run->Start>90.)
        {
            AddError(FString::Printf(TEXT("HitRace 超时，阶段 %d，距离 %.1f"),int32(Run->Step),Run->Approach.Distance));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
        auto* Router = World ? World->GetSubsystem<UGHImpactRouter>() : nullptr;
        if (!Pawn || !Pawn->GetPlayerState() || !Journal || !World->GetGameState() || !Router ||
            World->GetNetMode()!=NM_Client || Pawn->GetLocalRole()!=ROLE_AutonomousProxy) return false;
        if (Run->Step==FRun::Meet)
        {
            const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
            const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
            if (!View || !View->HasMouseCapture() || View->GetType()!=TEXT("SGHPlanetView") ||
                !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
            if (!TestTrue(TEXT("连接营地"),Tap(EKeys::J))) return true;
            Run->Step = FRun::Camp;
            return false;
        }
        const auto* Camp = Journal->State().Camp.Get();
        if (!IsValid(Camp)) return false;
        if (Run->Step==FRun::Camp)
        {
            if (!TestTrue(TEXT("关闭营地"),Tap(EKeys::J))) return true;
            if (Run->bFirst && !TestTrue(TEXT("首端召唤训练兽"),Journal->Send(EGHAction::Hunt)!=0)) return true;
            Run->Step = Run->bFirst ? FRun::Walk : FRun::Wait;
            return false;
        }
        auto* Beast = Camp->Beast.Get();
        if (!IsValid(Beast)) return false;
        if (Run->Step==FRun::Walk)
        {
            if (!Run->Approach.Ready(*Pawn,*Beast)) return false;
            if (!TestTrue(TEXT("真实轻点"),Mouse(EKeys::LeftMouseButton,true) && Mouse(EKeys::LeftMouseButton,false)))
                return true;
            Run->Step = FRun::Strike;
            return false;
        }
        if (Run->Step==FRun::Strike)
        {
            if (Router->Stats().LocalHits!=1 || Beast->Health()!=100) return false;
            UE_LOG(LogTemp,Display,TEXT("NetworkHitRace ready hp=100"));
            Run->Step = FRun::Wait;
            return false;
        }

        AGHPlanetCharacter* Other = nullptr;
        for (auto* Candidate : TActorRange<AGHPlanetCharacter>(World))
            if (Candidate->GetLocalRole()==ROLE_SimulatedProxy && Candidate->GetPlayerState()) Other = Candidate;
        if (!Other || Beast->Health()!=100 || !Run->Pair.Ready(*Pawn,*Other,Run->bFirst)) return false;
        if (!Run->ReadyAt) Run->ReadyAt = Now;
        if (Now-Run->ReadyAt<.65) return false;
        const auto Before = Router->Stats();
        if (!TestEqual(TEXT("晚加入只恢复当前血量，不补发上次命中"),Before.Hits,Run->bFirst ? 1 : 0)) return true;

        // 仅在当前测试进程将本机模拟包交给实际表现入口。客户端没有写生命或 RPC 的能力。
        const int32 Hp = Pawn->Health();
        const int64 Time = FMath::FloorToInt64(1000.*World->GetGameState()->GetServerWorldTimeSeconds());
        auto E = FGHImpactEvent::Contact(*Other,*Beast,EGHImpactSource::Melee,
            Beast->GetActorLocation(),Beast->GetActorForwardVector());
        E.Applied = 7;
        E.ServerMs = Time;
        const auto Deliver = [&](int64 Id)
        {
            E.EventSeq = Id;
            Router->Receive(*Other,E);
        };
        Deliver(300);
        Deliver(302); // 模拟 301 暂未到达
        Deliver(302);
        Deliver(301);
        Deliver(300);
        E.ServerMs = Time-2000;
        Deliver(303);
        E.ServerMs = Time;
        --E.Life;
        Deliver(304);
        ++E.Life;
        --E.Encounter;
        Deliver(305);
        ++E.Encounter;
        Deliver(369);
        Deliver(302); // 旧序号跨越两个掩码
        Deliver(600); // 整段丢弃后仍可继续接收
        Deliver(302);

        const auto& After = Router->Stats();
        TestEqual(TEXT("仅呈现五条有效结果"),After.Hits-Before.Hits,5);
        TestEqual(TEXT("乱序和过旧重复包"),After.Duplicates-Before.Duplicates,4);
        TestEqual(TEXT("过期不播"),After.Expired-Before.Expired,1);
        TestEqual(TEXT("角色及目标换代"),After.Stale-Before.Stale,2);
        TestEqual(TEXT("旁观无镜震"),After.Shakes,Before.Shakes);
        TestEqual(TEXT("旁观无飘字"),After.Numbers,Before.Numbers);
        TestEqual(TEXT("无额外扣血"),Beast->Health(),100);
        TestEqual(TEXT("不改变玩家生命"),Pawn->Health(),Hp);

        // 同一帧送入四个方向的受击，检查命中时的相对方向以及真实 Quinn 骨骼的叠加结果。
        GH::Animation::FAnimLibrary Library;
        auto& Mesh = *Pawn->GetMesh();
        const auto& Base = Mesh.GetComponentSpaceTransforms();
        const int32 Foot = Mesh.GetBoneIndex(TEXT("foot_l")), Head = Mesh.GetBoneIndex(TEXT("head"));
        if (!TestTrue(TEXT("受击骨骼就绪"),Base.IsValidIndex(Foot) && Base.IsValidIndex(Head))) return true;
        const FVector Directions[] = {FVector::ForwardVector,-FVector::ForwardVector,-FVector::RightVector,FVector::RightVector};
        const FName Expected[] = {TEXT("HitFront"),TEXT("HitBack"),TEXT("HitLeft"),TEXT("HitRight")};
        for (int32 I=0; I<4; ++I)
        {
            const FVector Direction = Other->GetActorQuat().RotateVector(Directions[I]);
            E = FGHImpactEvent::Contact(*Other,*Beast,EGHImpactSource::Counter,
                Other->GetActorLocation()+Direction*40.,Direction);
            E.Applied = 7;
            E.ServerMs = Time;
            Deliver(610+I);
            const auto Reaction = Router->Pose(*Other,Other->Actions().View(),false);
            TestEqual(TEXT("按来袭方向选片"),Reaction.ReactionClip,Expected[I]);
            TArray<FTransform> Pose = Base;
            TestTrue(TEXT("读取方向受击片段"), Library.Blend(Mesh,Pose,Reaction.ReactionClip,.25f,
                Reaction.ReactionWeight,0.f,FQuat::Identity,GH::Animation::EClipMode::Reaction));
            TestTrue(TEXT("受击保留脚步并带动头部"),Pose[Foot].Equals(Base[Foot]) && !Pose[Head].Equals(Base[Head],.01));
        }
        E.Outcome = EGHImpactOutcome::Blocked;
        Deliver(614);
        TestTrue(TEXT("格挡不套用受击片段"),Router->Pose(*Other,Other->Actions().View(),false).ReactionClip.IsNone());
        E.Outcome = EGHImpactOutcome::Parried;
        Deliver(615);
        TestTrue(TEXT("弹反不套用受击片段"),Router->Pose(*Other,Other->Actions().View(),false).ReactionClip.IsNone());
        UE_LOG(LogTemp,Display,TEXT("NetworkHitRace OK first=%d hp=%d injected=%d duplicate=%d"),
            Run->bFirst,Beast->Health(),After.Hits-Before.Hits,After.Duplicates-Before.Duplicates);
        return true;
    }));
    return true;
}
#endif
