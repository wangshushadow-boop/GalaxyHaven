#include "Mount/GHMountComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHToolPose.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMountNetworkTest, "GalaxyHaven.Network.Mount",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

namespace GH::MountTest
{
    // 两端都上车。编号较小的玩家驱动角色，另一端收到真实位移后先下车作为确认。
    enum class EStep { Landing, Open, Mount, Block, Ride, Dismount, Finish };

    static bool HasModel(const AGHPlanetCharacter& Pawn, bool bVisible)
    {
        if (Pawn.Mount().IsMounted() != bVisible) return false;
        for (const TCHAR* Tag : {TEXT("MountFrame"),TEXT("MountWheel")})
        {
            auto* Part = Pawn.FindComponentByTag<UDynamicMeshComponent>(Tag);
            if (!Part || Part->IsVisible() != bVisible || Part->IsCollisionEnabled() ||
                !Part->GetMesh() || Part->GetMesh()->TriangleCount() == 0) return false;
        }
        return true;
    }

    // 在已落座的副本上合成两个瞄准方向。正式路径只有获准座位的长弓可以射击。
    static bool CheckSeatAim(USkeletalMeshComponent& Mesh)
    {
        const auto& Seat = Mesh.GetComponentSpaceTransforms();
        const int32 Hand = Mesh.GetBoneIndex(TEXT("hand_r"));
        if (!Seat.IsValidIndex(Hand)) return false;
        Planet::FToolPose Tool;
        Animation::FPoseInput Input;
        Input.Base = Animation::EBase::Mounted;
        Input.Item = EGHHeldItem::BlockGun;
        Input.bUsing = true;
        Input.ToolPhase = .4f;
        Input.Delta = 1.f/60.f;
        if (Animation::Resolve(Input).bEquipment) return false;
        FVector Last = Seat[Hand].GetLocation();
        for (const double X : {-150.,150.})
        {
            auto Copy = Seat;
            Animation::FPoseTrace Trace;
            Input.Target = Mesh.GetComponentTransform().TransformPosition(FVector(X,400,150));
            Tool.Apply(Mesh,Copy,Input,Trace);
            if (FVector::Dist(Copy[Hand].GetLocation(),Last) < 1. || !Copy[0].Equals(Seat[0])) return false;
            Last = Copy[Hand].GetLocation();
            for (const TCHAR* Name : {TEXT("pelvis"),TEXT("thigh_l"),TEXT("thigh_r"),TEXT("calf_l"),
                TEXT("calf_r"),TEXT("foot_l"),TEXT("foot_r")})
            {
                const int32 Id = Mesh.GetBoneIndex(Name);
                if (!Copy.IsValidIndex(Id) || !Copy[Id].Equals(Seat[Id])) return false;
            }
        }
        return true;
    }

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        EStep Step = EStep::Landing;
        double Started = FPlatformTime::Seconds();
        double WaitUntil = 0;
        int32 Pending = 0;
        int32 InitialWood = 0;
        bool bDriver = false;
        FKey HeldKey;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        FVector Start = FVector::ZeroVector;
        FVector BeforeDismount = FVector::ZeroVector;
        double Peak = 0;
        double Distance = 0;

        void Stop()
        {
            if (!HeldKey.IsValid()) return;
            FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(HeldKey,FModifierKeysState(),0,false,0,0));
            HeldKey = EKeys::Invalid;
        }

        bool Fail(const TCHAR* Reason)
        {
            Stop();
            Test.AddError(FString::Printf(TEXT("NetworkMount %s 驾驶端=%d 阶段=%d 请求=%d 速度=%.1f 位移=%.1f"),
                Reason,bDriver,int32(Step),Pending,Peak,Distance));
            return true;
        }

        bool Send(UGHJourney& Session, EGHAction Action, EStep Next)
        {
            Step = Next;
            Pending = Session.Send(Action);
            return !Pending && Fail(TEXT("指令未发送"));
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 65.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Stock = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Session || !Stock || World->GetNetMode() != NM_Client ||
                Local->GetLocalRole() != ROLE_AutonomousProxy || !Stock->GetSnapshot().Revision) return false;
            const auto& Bag = Stock->GetSnapshot();
            const auto* Move = Local->GetCharacterMovement();
            if (Step == EStep::Landing)
            {
                if (!Move->IsMovingOnGround() || !Local->GetMesh()->GetSkeletalMeshAsset()) return false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState() ||
                        !Other->GetMesh()->GetSkeletalMeshAsset()) continue;
                    Partner = Other;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
                    Start = (bDriver ? Local : Other)->GetActorLocation();
                    InitialWood = Bag.Quantity(Inventory::Wood);
                    Local->Hands().EquipEntry(GH::Pack::EEntry::Empty);
                    return Send(*Session,EGHAction::Open,EStep::Open);
                }
                return false;
            }

            auto* Remote = Partner.Get();
            if (!Remote) return Fail(TEXT("对端角色离开"));
            const auto& Reply = Session->Last();
            const auto& State = Session->State();
            if (Pending)
            {
                if (Reply.Id != Pending || State.Revision < Reply.Revision) return false;
                const auto Expected = Step == EStep::Block ? EGHResult::Blocked : EGHResult::Success;
                if (Reply.Action != Session->LastRequest().Action || Reply.Result != Expected || Reply.bReplay)
                    return Fail(*FString::Printf(TEXT("服务端裁决异常 操作=%d 结果=%d"),int32(Reply.Action),int32(Reply.Result)));
                Pending = 0;
            }
            const auto* Camp = State.Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Camp->Remaining(EGHAction::Harvest) != 1 || Bag.Quantity(Inventory::Wood) != InitialWood)
                return Fail(TEXT("被拒绝的采集改变了木材数量"));
            if (Step == EStep::Open)
            {
                if (!Move->IsMovingOnGround() || !Camp->InReach(*Local)) return false;
                if (Local->HeldItem() != EGHHeldItem::Empty || Local->Mount().IsMounted())
                    return Fail(TEXT("上车前角色状态错误"));
                return Send(*Session,EGHAction::Mount,EStep::Mount);
            }
            if (Step == EStep::Mount)
            {
                if (!HasModel(*Local,true) || !HasModel(*Remote,true)) return false;
                if (Move->GetMaxSpeed() != Local->Mount().SpeedLimit() || Local->Actions().Allows(EGHMotion::Roll) ||
                    Local->Actions().Allows(EGHMotion::Strike) || Local->Actions().Allows(EGHMotion::Tool))
                    return Fail(TEXT("骑乘速度或动作互斥错误"));
                Local->RequestRoll(true);
                WaitUntil = World->GetTimeSeconds() + .55;
                return Send(*Session,EGHAction::Harvest,EStep::Block);
            }
            if (Local->GetTraversal() != EGHTraversal::None || Remote->GetTraversal() != EGHTraversal::None)
                return Fail(TEXT("骑乘时发生翻滚"));
            if (Step == EStep::Block)
            {
                if (World->GetTimeSeconds() < WaitUntil) return false;
                Local->RequestRoll(false);
                if (!HasModel(*Local,true) || Local->GetVelocity().Size() > 100.)
                    return Fail(TEXT("翻滚或采集打断骑乘"));
                if (!CheckSeatAim(*Local->GetMesh())) return Fail(TEXT("合成瞄准未能独立于座位"));
                if (bDriver)
                {
                    // 朝远离搭档的方向行驶，使用地表视图实际处理的移动键。
                    const FVector Toward = Remote->GetActorLocation() - Local->GetActorLocation();
                    HeldKey = Local->GetActorForwardVector().Dot(Toward) <= 0 ? EKeys::W : EKeys::S;
                    FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(HeldKey,FModifierKeysState(),0,false,0,0));
                    WaitUntil = World->GetTimeSeconds() + 5.;
                }
                Step = EStep::Ride;
            }
            if (Step == EStep::Ride)
            {
                const auto* Driver = bDriver ? Local : Remote;
                if (!HasModel(*Driver,true)) return Fail(TEXT("移动中坐骑消失"));
                const FVector P = Driver->GetActorLocation();
                const FVector Up = Planet::FrameFor(World).UpAt(P);
                if (Driver->GetCharacterMovement()->GetGravityDirection().Dot(Up) > -.99 ||
                    Driver->GetActorUpVector().Dot(Up) < .99) return Fail(TEXT("球面重力或朝向错误"));
                Peak = FMath::Max(Peak,FVector::VectorPlaneProject(Driver->GetVelocity(),Up).Size());
                Distance = FMath::Max(Distance,FVector::Dist(P,Start));
                if (bDriver)
                {
                    if (Distance >= 600.) Stop();
                    if (HeldKey.IsValid() && World->GetTimeSeconds() > WaitUntil) return Fail(TEXT("驾驶输入未产生足够位移"));
                    if (HeldKey.IsValid() || !HasModel(*Remote,false) || Local->GetVelocity().Size() > 5. ||
                        !Move->IsMovingOnGround()) return false;
                }
                if (Peak < 800. || Distance < 300.) return false;
                BeforeDismount = Local->GetActorLocation();
                return Send(*Session,EGHAction::Dismount,EStep::Dismount);
            }
            if (Step == EStep::Dismount)
            {
                if (!HasModel(*Local,false)) return false;
                if (FVector::Dist(BeforeDismount,Local->GetActorLocation()) > 20. || !Move->IsMovingOnGround() ||
                    Move->GetMaxSpeed() != Move->MaxWalkSpeed || !Local->Actions().Allows(EGHMotion::Roll))
                    return Fail(TEXT("下车时出现瞬移或未恢复步行"));
                Step = EStep::Finish;
            }
            if (!HasModel(*Remote,false)) return false;
            UE_LOG(LogTemp,Display,TEXT("NetworkMount OK driver=%d peak=%.1f distance=%.1f walk=%.1f"),
                bDriver,Peak,Distance,Move->GetMaxSpeed());
            return true;
        }
    };
}

bool FGHMountNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::MountTest::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{ return Run->Tick(); }));
    return true;
}
#endif
