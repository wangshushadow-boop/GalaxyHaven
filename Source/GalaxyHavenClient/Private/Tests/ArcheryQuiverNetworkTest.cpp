#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/MeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Tests/ArcheryInput.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHSlateTest.h"

namespace GH::QuiverTests
{
    enum class EStep { Meet, Camp, Drop, Pickup, Cancelled, Shoot, Empty, Refill, Ride, Lost, Finish };

    struct FRun
    {
        FAutomationTestBase& Test;
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        PoseTests::FReadyPair Pair;
        EStep Step = EStep::Meet;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        bool bDriver = false, bSawEmpty = false, bSawNew = false, bSawSeat = false;
        double Start = FPlatformTime::Seconds(), Wait = 0.;
        int32 Wood = 0, ActiveDraw = 0;

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("ArcheryQuiver %s 驾驶端=%d 阶段=%d 空袋=%d 补箭=%d 骑射=%d"),
                Why,bDriver,int32(Step),bSawEmpty,bSawNew,bSawSeat));
            return true;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now-Start > 70.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            if (!Local || !Bag || !Journal || !Bag->GetSnapshot().Revision || !Local->GetPlayerState() ||
                Local->GetLocalRole()!=ROLE_AutonomousProxy) return false;
            const int32 Logs = Bag->GetSnapshot().Quantity(Inventory::Wood);
            if (Step==EStep::Meet)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Peer->GetLocalRole()!=ROLE_SimulatedProxy || !Peer->GetPlayerState()) continue;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
                    if (!Pair.Ready(*Local,*Peer,bDriver)) return false;
                    Partner = Peer;
                    Wood = Logs;
                    Step = EStep::Camp;
                    if (bDriver && !Tap(EKeys::J)) return Fail(TEXT("连接营地失败"));
                    break;
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("同伴离开"));
            auto* Rider = bDriver ? Local : Peer;
            const auto& Ranged = *Rider->Ranged();
            const auto& Seat = *Rider->Mount();
            const auto* Arrow = Rider->FindComponentByTag<UMeshComponent>(TEXT("NockedArrow"));
            const int32 Arrows = Bag->ArrowCount();
            if (Ranged.BowShots()>1) return Fail(TEXT("取消后多射"));
            if (Ranged.BowShots()==1 && Rider->HeldItem()==EGHHeldItem::Bow && Arrow)
            {
                float Phase;
                FVector Target;
                if (!Wait && !bDriver) Wait = Now+1.;
                if (!Ranged.GetUse(Phase,Target) && Now>=Wait && !Ranged.ArrowReady() && !Arrow->IsVisible())
                    bSawEmpty = true;
                bSawNew |= bSawEmpty && Ranged.ArrowReady() && Arrow->IsVisible();
                bSawSeat |= Seat.IsMounted() && Ranged.DrawingBow();
            }
            if (!bDriver)
            {
                if (Logs!=Wood || Arrows!=30) return Fail(TEXT("旁观者背包改变"));
                // 观察者等完整冷却结束后确认空弦，再用换剑通知射手补箭。
                if (bSawEmpty && Local->HeldItem()!=EGHHeldItem::Sword) Tap(EKeys::K);
                if (Seat.HasSeat() || Rider->HeldItem()!=EGHHeldItem::Sword) return false;
            }
            else
            {
                if (Now<Wait) return false;
                switch (Step)
                {
                case EStep::Camp:
                    if (!IsValid(Journal->State().Camp)) return false;
                    if (!Tap(EKeys::J) || !Tap(EKeys::U)) return Fail(TEXT("持弓失败"));
                    Step = EStep::Drop;
                    return false;
                case EStep::Drop:
                {
                    auto* Parcel = Bag->PickupOption().Selected<AGHGroundItem>();
                    if (Arrows!=1 || !Parcel) return false;
                    if (!Mouse(EKeys::LeftMouseButton,true) || !Ranged.DrawingBow()) return Fail(TEXT("无法开始拉弓"));
                    const int32 LastDraw = Ranged.BowRequest();
                    Local->Ranged()->CancelBow();
                    Mouse(EKeys::LeftMouseButton,false);
                    if (!Mouse(EKeys::LeftMouseButton,true) || !Ranged.DrawingBow() || Ranged.BowRequest() == LastDraw)
                        return Fail(TEXT("无法重新拉弓"));
                    ActiveDraw = Ranged.BowRequest();
                    Local->ServerPickUp(FGHActionEpoch(*Local), Parcel, Parcel->Contents.Count, LastDraw);
                    Step = EStep::Pickup;
                    Wait = Now+.4;
                    return false;
                }
                case EStep::Pickup:
                    if (Ranged.BowRequest()!=ActiveDraw || Logs!=Wood || Arrows!=1)
                        return Fail(TEXT("旧拾取请求打断新拉弓或改变库存"));
                    if (!Local->GetToolFeedback().EqualTo(Interaction::Failure(Interaction::EVerb::PickUp, EGHResult::Stale)))
                        return false;
                    if (!Tap(EKeys::R) || Ranged.BowNotice().IsEmpty() || Arrows!=1 || Logs!=Wood)
                        return Fail(TEXT("拉弓时制箭缺少提示或改变库存"));
                    if (!Ranged.DrawingBow() || Local->Actions().Allows(EGHMotion::Interact) ||
                        !Tap(EKeys::F) || Ranged.DrawingBow()) return Fail(TEXT("拾取未打断拉弓"));
                    Mouse(EKeys::LeftMouseButton,false);
                    Step = EStep::Cancelled;
                    return false;
                case EStep::Cancelled:
                {
                    if (Logs!=Wood+1) return false;
                    if (Arrows!=1 || Ranged.BowShots()) return Fail(TEXT("拾取误射"));
                    if (!Tap(EKeys::Escape)) return Fail(TEXT("释放光标失败"));
                    const auto View = SlateTests::PlanetView();
                    const auto Button = SlateTests::FindWidget(View.ToSharedRef(),TEXT("CampOpen"));
                    if (!Button) return Fail(TEXT("找不到营地按钮"));
                    const auto& Geo = Button->GetCachedGeometry();
                    const auto& Root = View->GetCachedGeometry();
                    const FVector2D Center = Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
                    const FVector2D UV = FVector2D(Root.AbsoluteToLocal(Center))/FVector2D(Root.GetLocalSize());
                    if (!PointerAt({.42,.45},true) || !Ranged.DrawingBow() || !PointerAt(UV,false) ||
                        Ranged.DrawingBow() || Ranged.BowCooldown()>0. || View->HasMouseCapture())
                        return Fail(TEXT("拖到营地按钮松手未取消拉弓"));
                    if (!PointerAt({.42,.45},true) || !Ranged.DrawingBow() || View->IsMouseLook())
                        return Fail(TEXT("自由光标开弓失败"));
                    Step = EStep::Shoot;
                    Wait = Now+.3;
                    return false;
                }
                case EStep::Shoot:
                    if (Ranged.BowDrawWait() > 0.) return false;
                    if (!PointerAt({.58,.45},false) || Ranged.DrawingBow() || SlateTests::PlanetView()->HasMouseCapture() ||
                        !SlateTests::ClickButton("ResumeLook")) return Fail(TEXT("自由光标松弦或恢复环视失败"));
                    Step = EStep::Empty;
                    Wait = Now+1.;
                    return false;
                case EStep::Empty:
                    if (!bSawEmpty || Peer->HeldItem()!=EGHHeldItem::Sword) return false;
                    Mouse(EKeys::LeftMouseButton,true);
                    if (Arrows || Ranged.DrawingBow()) return Fail(TEXT("空袋仍可拉弓"));
                    Mouse(EKeys::LeftMouseButton,false);
                    if (!Tap(EKeys::R)) return Fail(TEXT("制箭按键失败"));
                    Step = EStep::Refill;
                    return false;
                case EStep::Refill:
                    if (!bSawNew || Arrows!=10 || Logs!=Wood) return false;
                    if (!Tap(EKeys::H)) return Fail(TEXT("上车按键失败"));
                    Step = EStep::Ride;
                    return false;
                case EStep::Ride:
                    if (!Seat.IsMounted()) return false;
                    if (!Mouse(EKeys::LeftMouseButton,true) || !Ranged.DrawingBow()) return Fail(TEXT("无法骑射"));
                    Step = EStep::Lost;
                    return false;
                case EStep::Lost:
                    if (Seat.HasSeat() || Seat.IsMounted() || Ranged.DrawingBow()) return false;
                    Mouse(EKeys::LeftMouseButton,false);
                    if (!Tap(EKeys::K)) return Fail(TEXT("座位失效后无法换装"));
                    Step = EStep::Finish;
                    Wait = Now+.5;
                    return false;
                case EStep::Finish:
                    if (Arrows!=10 || Logs!=Wood) return Fail(TEXT("失去座位后重复扣箭"));
                    break;
                default: return Fail(TEXT("未知阶段"));
                }
            }
            if (!bSawEmpty || !bSawNew || !bSawSeat || Ranged.DrawingBow() || Seat.IsMounted() || Ranged.BowShots()!=1)
                return Fail(TEXT("两端搭箭、座位失效或发射次数错误"));
            UE_LOG(LogTemp,Display,TEXT("NetworkArcheryQuiver OK driver=%d shots=1 empty=1 refill=1 lost=1"),bDriver);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuiverNetworkTest,"GalaxyHaven.Network.ArcheryQuiver",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHQuiverNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::QuiverTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
