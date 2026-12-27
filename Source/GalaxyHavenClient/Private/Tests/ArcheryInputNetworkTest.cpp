#include "Tests/ArcheryInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/MeshComponent.h"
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
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"

namespace GH::ArcheryInput
{
    enum class EStep { Meet, Camp, Summon, Mount, Aim, Draw, Ride, Hit, Dismount, Refill, Observe };

    struct FRun
    {
        FAutomationTestBase& Test;
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        EStep Step = EStep::Meet;
        double Started = FPlatformTime::Seconds();
        int32 Wood = 0;
        bool bDriver = false, bSteer = false, bEmpty = false;
        FVector Start = FVector::ZeroVector, Facing = FVector::ZeroVector;
        double BaseFov = 0., MovingDraw = 0., Turn = 0.;

        bool Fail(const TCHAR* Why)
        {
            if (Step == EStep::Ride)
            {
                Key(EKeys::W,false);
                Key(EKeys::D,false);
            }
            Test.AddError(FString::Printf(TEXT("骑射输入 %s 驾驶端=%d 阶段=%d 拉弓移速=%.1f 转向=%.1f"),
                Why,bDriver,int32(Step),MovingDraw,Turn));
            return true;
        }

        bool Done()
        {
            UE_LOG(LogTemp,Display,TEXT("NetworkArcheryInput OK driver=%d shots=1 hp=80 speed=%.1f turn=%.1f"),
                bDriver,MovingDraw,Turn);
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds()-Started > 75.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            const auto* Camera = PC ? Cast<ACameraActor>(PC->GetViewTarget()) : nullptr;
            if (!Local || !Local->GetPlayerState() || !Session || !Bag || !Camera || !Bag->GetSnapshot().Revision ||
                World->GetNetMode()!=NM_Client || Local->GetLocalRole()!=ROLE_AutonomousProxy) return false;
            const int32 Logs = Bag->GetSnapshot().Quantity(Inventory::Wood);
            const int32 Arrows = Bag->ArrowCount();
            if (Step == EStep::Meet)
            {
                const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                if (!View || View->GetType()!=TEXT("SGHPlanetView") || !View->HasMouseCapture() ||
                    !Local->GetCharacterMovement()->IsMovingOnGround() || !Arrows) return false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole()!=ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
                    Partner = Other;
                    Wood = Logs;
                    if (Arrows!=30 || !Tap(EKeys::J)) return Fail(TEXT("初始箭袋或 J 键错误"));
                    Step = EStep::Camp;
                    break;
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("搭档离开"));
            auto* Camp = Session->State().Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step == EStep::Camp)
            {
                if (!Tap(EKeys::J)) return Fail(TEXT("J 未关闭营地"));
                // 只用营地命令准备靶子。观察者装备长弓通知驾驶员已就绪。
                if (bDriver ? !Session->Send(EGHAction::Hunt) : !Tap(EKeys::U)) return Fail(TEXT("准备失败"));
                Step = bDriver ? EStep::Summon : EStep::Observe;
                return false;
            }
            auto* Beast = Camp->Beast.Get();
            if (!IsValid(Beast)) return false;
            auto* Driver = bDriver ? Local : Peer;
            const auto& Ranged = Driver->Ranged();
            const bool Riding = Driver->Mount().IsMounted();
            const double Speed = Driver->GetVelocity().Size();
            const auto* Arrow = Driver->FindComponentByTag<UMeshComponent>(TEXT("NockedArrow"));
            if (Riding && Ranged.DrawingBow() && Arrow && Arrow->IsVisible())
            {
                if (Facing.IsNearlyZero()) Facing = Driver->GetActorForwardVector();
                MovingDraw = FMath::Max(MovingDraw,Speed);
                Turn = FMath::Max(Turn,FMath::RadiansToDegrees(FMath::Acos(Facing.Dot(Driver->GetActorForwardVector()))));
            }
            if (!bDriver)
            {
                if (Logs!=Wood || Arrows!=30) return Fail(TEXT("误扣旁观者库存"));
                bEmpty |= Ranged.BowShots()==1 && Arrow && !Arrow->IsVisible() && Driver->HeldItem()==EGHHeldItem::Bow;
                if (Driver->HeldItem()!=EGHHeldItem::Sword || Riding || Beast->Health()!=80) return false;
                if (Ranged.BowShots()!=1 || MovingDraw<250. || !bEmpty)
                    return Fail(TEXT("旁观者未看见移动搭箭或松弦"));
                return Done();
            }
            const FVector Target = Beast->GetActorLocation();
            switch (Step)
            {
            case EStep::Summon:
                if (Peer->HeldItem()!=EGHHeldItem::Bow) return false;
                if (Beast->Health()!=120 || !Tap(EKeys::H)) return Fail(TEXT("训练目标或 H 键错误"));
                Step = EStep::Mount;
                return false;
            case EStep::Mount:
                if (!Riding) return false;
                BaseFov = Camera->GetCameraComponent()->FieldOfView;
                if (!Tap(EKeys::U) || Local->HeldItem()!=EGHHeldItem::Bow ||
                    !Mouse(EKeys::RightMouseButton,true) || !Move({90.,-30.}))
                    return Fail(TEXT("骑乘换弓或过肩转镜失败"));
                Step = EStep::Aim;
                return false;
            case EStep::Aim:
                if (Camera->GetCameraComponent()->FieldOfView > BaseFov-10. || !Aim(*PC,Target)) return false;
                if (Ranged.BowSightWeight()<=0.f || Ranged.BowPoseDirection().IsNearlyZero() ||
                    Ranged.DrawingBow() || Arrows!=30 || Ranged.BowShots()!=0)
                    return Fail(TEXT("右键瞄准应举弓且不蓄力、不扣箭"));
                if (!Mouse(EKeys::LeftMouseButton,true) || !Ranged.DrawingBow())
                    return Fail(TEXT("准星瞄准后未拉弓"));
                Step = EStep::Draw;
                return false;
            case EStep::Draw:
                if (!Ranged.DrawingBow()) return Fail(TEXT("静止蓄力被打断"));
                if (!Aim(*PC,Target) || Ranged.BowCharge()<1.f) return false;
                PoseTests::CaptureFrame(TEXT("RideDraw"),true);
                Start = Local->GetActorLocation();
                if (!Key(EKeys::W,true)) return Fail(TEXT("未收到前进输入"));
                Step = EStep::Ride;
                return false;
            case EStep::Ride:
            {
                if (!Riding || !Ranged.DrawingBow()) return Fail(TEXT("合法转向被打断"));
                const bool Aligned = Aim(*PC,Target,28.);
                if (!bSteer && Speed>=300.)
                {
                    bSteer = Key(EKeys::D,true);
                    if (!bSteer) return Fail(TEXT("未收到转向输入"));
                }
                if (!Aligned || !bSteer || Speed<700. || Turn<12. || FVector::Distance(Start,Local->GetActorLocation())<100.)
                    return false;
                UE_LOG(LogTemp,Display,TEXT("ArcheryInput release speed=%.1f turn=%.1f distance=%.1f"),
                    Speed,Turn,FVector::Distance(Start,Local->GetActorLocation()));
                const bool Released = Mouse(EKeys::LeftMouseButton,false);
                Key(EKeys::D,false);
                Key(EKeys::W,false);
                if (!Released || Ranged.DrawingBow() || !Mouse(EKeys::RightMouseButton,false))
                    return Fail(TEXT("松手未结束骑射"));
                Step = EStep::Hit;
                return false;
            }
            case EStep::Hit:
                if (Ranged.BowShots()!=1 || Beast->Health()!=80 || Arrows!=29 || Speed>5. || !Ranged.ArrowReady()) return false;
                PoseTests::CaptureFrame(TEXT("RideHit"),true);
                if (!Tap(EKeys::H)) return Fail(TEXT("未收到下车输入"));
                Step = EStep::Dismount;
                return false;
            case EStep::Dismount:
                if (Riding) return false;
                if (!Tap(EKeys::R)) return Fail(TEXT("未收到制箭输入"));
                Step = EStep::Refill;
                return false;
            case EStep::Refill:
                if (Arrows!=30 || Logs!=Wood-1) return false;
                if (Ranged.BowShots()!=1 || Beast->Health()!=80 || !Tap(EKeys::K) || Local->HeldItem()!=EGHHeldItem::Sword)
                    return Fail(TEXT("射击结算或换剑错误"));
                return Done();
            default: return Fail(TEXT("阶段异常"));
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArcheryInputTest,"GalaxyHaven.Network.ArcheryInput",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHArcheryInputTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::ArcheryInput::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{ return Run->Tick(); }));
    return true;
}
#endif
