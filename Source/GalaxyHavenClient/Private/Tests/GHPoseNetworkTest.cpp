#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/GHPoseTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/RotatingMovementComponent.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"

namespace GH::PoseTests
{
    using A = EGHAction;
    using P = EGHParam;
    using R = EGHResult;

    // 在最终姿态回调记录实际选中的手势。回执成功本身不能证明客户端播过。
    struct FObserved
    {
        int32 Harvest = 0, Mine = 0, Operate = 0, Pickup = 0;
        float Seconds = 0;
        void Record(const Animation::FPoseInput& Input)
        {
            switch (Input.Gesture)
            {
            case EGHWorkGesture::Harvest: Harvest = Input.GestureId; break;
            case EGHWorkGesture::Mine: Mine = Input.GestureId; break;
            case EGHWorkGesture::Pickup: Pickup = Input.GestureId; break;
            case EGHWorkGesture::Operate:
                Operate = Input.GestureId;
                Seconds = Input.GestureDuration;
                break;
            default: break;
            }
        }
    };

    struct FRun
    {
        FAutomationTestBase& Test;
        const bool bDebug;
        bool bLate = false;
        FReadyPair Pair;
        bool bFirst = false, bWon = false;
        int32 Step = 0, Wood = 0, Pending = 0, Activated = 0;
        bool bReplay = false;
        double Since = FPlatformTime::Seconds(), Earliest = 0., Started = -1.;
        TWeakObjectPtr<AGHPlanetCharacter> Local, Peer;
        EVisibilityBasedAnimTickOption LocalVisibility{}, PeerVisibility{};
        FDelegateHandle Subscription;
        FObserved Own, Other;

        FRun(FAutomationTestBase& InTest, bool bInDebug) : Test(InTest), bDebug(bInDebug) {}
        ~FRun()
        {
            if (Subscription.IsValid()) Animation::OnPose().Remove(Subscription);
            if (Local.IsValid()) Local->GetMesh()->VisibilityBasedAnimTickOption = LocalVisibility;
            if (Peer.IsValid()) Peer->GetMesh()->VisibilityBasedAnimTickOption = PeerVisibility;
        }

        void Capture(const AActor& Actor, const Animation::FPoseInput& Input, const Animation::FPoseTrace& Trace)
        {
            if (Trace.Plan.Upper != Animation::EUpper::Gesture || !Input.GestureId) return;
            if (Local.Get() == &Actor) Own.Record(Input);
            if (Peer.Get() == &Actor) Other.Record(Input);
        }

        bool Fail(const TCHAR* Message)
        {
            Test.AddError(FString::Printf(TEXT("生产动作阶段 %d 首端=%d 本机采/开/领=%d/%d/%d 对方开=%d %s"),
                Step, bFirst, Own.Harvest, Own.Operate, Own.Pickup, Other.Operate, Message));
            return true;
        }

        bool Wait(int32 RequestId, int32 Next)
        {
            Pending = RequestId;
            Step = Next;
            return !Pending && Fail(TEXT("请求未发出"));
        }

        bool Replay(UGHJourney& Journey, int32 Next)
        {
            Journey.ServerAct(Journey.LastRequest());
            Pending = Journey.LastRequest().Id;
            bReplay = true;
            Step = Next;
            return false;
        }

        bool Tick()
        {
            const double Now = FPlatformTime::Seconds();
            if (Now - Since > 55.) return Fail(TEXT("超时"));
            if (Now < Earliest) return false;
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Pack = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            auto* Service = PC ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
            if (!Pawn || !Journey || !Pack || !Pawn->GetPlayerState() || World->GetNetMode() != NM_Client ||
                (bDebug && (!Service || !Service->SessionId()))) return false;
            const auto& Bag = Pack->GetSnapshot();
            const auto& J = Journey->State();
            const auto& Reply = Journey->Last();
            if (!Bag.Revision || !Bag.Layout.Version) return false;
            if (!Step)
            {
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (bLate)
                {
                    bFirst = Service->CanWrite();
                    return Wait(Journey->Send(A::Open),1);
                }
                for (auto* Actor : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Actor->GetLocalRole() != ROLE_SimulatedProxy || !Actor->GetPlayerState()) continue;
                    Local = Pawn;
                    Peer = Actor;
                    LocalVisibility = Pawn->GetMesh()->VisibilityBasedAnimTickOption;
                    PeerVisibility = Actor->GetMesh()->VisibilityBasedAnimTickOption;
                    Pawn->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
                    Actor->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
                    Subscription = Animation::OnPose().AddRaw(this,&FRun::Capture);
                    Wood = Bag.Quantity(Inventory::Wood);
                    bFirst = bDebug ? Service->CanWrite() :
                        Pawn->GetPlayerState()->GetPlayerId() < Actor->GetPlayerState()->GetPlayerId();
                    return Wait(Journey->Send(A::Open),1);
                }
                return false;
            }
            if (Pending)
            {
                if (Reply.Id != Pending || (bReplay && !Reply.bReplay) || J.Revision < Reply.Revision ||
                    Bag.Revision < Reply.Inventory || Bag.Layout.Version < Reply.Layout) return false;
                const auto& Request = Journey->LastRequest();
                if (Reply.Action != Request.Action || Reply.DefinitionId != Request.DefinitionId)
                    return Fail(TEXT("生产动作回执与请求不一致"));
                Pending = 0;
                bReplay = false;
            }
            if (!IsValid(J.Camp) || (!bLate && !Peer.IsValid())) return false;
            auto* Motor = J.Camp->FindComponentByClass<URotatingMovementComponent>();
            if (!Motor) return false;
            if (bLate) return LateJoin(*Journey,*Service,*Motor);
            return bDebug ? DebugCase(*Journey,*Service,*Motor) : Production(*Journey,Bag,*Motor);
        }

        // 等第一端真实开工后再拉起第二个进程，不能用开工瞬间的多播恢复运转。
        bool LateJoin(UGHJourney& Journey, UGHDebugComponent& Service, URotatingMovementComponent& Motor)
        {
            const auto* OrderDurationMs = GH::Debug::Find(TEXT("Crafting.OrderDurationMs"));
            if (!OrderDurationMs) return Fail(TEXT("未找到测试所需的报价参数"));
            const auto& J = Journey.State();
            const auto& Workplace = J.Production.Places.Last();
            const auto& Camp = *J.Camp;
            if (Journey.Last().Result != R::Success) return Fail(TEXT("营地操作被拒"));
            if (!bFirst && (Workplace.Order.Id || Workplace.Order.EndTime || Workplace.Order.DurationMs))
                return Fail(TEXT("晚加入泄漏私人工单"));
            switch (Step)
            {
            case 1:
                if (!bFirst)
                {
                    if (!Camp.IsOperating() || !Motor.IsComponentTickEnabled()) return false;
                    Started = Camp.OperationStart();
                    return Wait(Journey.Send(A::Harvest),4);
                }
                if (!Service.Submit({{OrderDurationMs->Id,45000}})) return Fail(TEXT("开工计时设置失败"));
                Step = 2;
                return false;
            case 2:
                if (Service.Tuning()->Get(OrderDurationMs->Id) != 45000.) return false;
                return Wait(Journey.SendDefinition(A::StartRecipe,2001),3);
            case 3:
                if (Workplace.Order.Stage != EGHOrder::Running || !Camp.IsOperating() || !Motor.IsComponentTickEnabled()) return false;
                Started = Camp.OperationStart();
                UE_LOG(LogTemp,Display,TEXT("NetworkDebugAnimationJoin ready"));
                Step = 4;
                return false;
            case 4:
                if (Camp.Remaining(EGHAction::Harvest) != 0) return false;
                if (Camp.OperationStart() != Started || !Motor.IsComponentTickEnabled())
                    return Fail(TEXT("晚加入或更新采集点重置了设施"));
                UE_LOG(LogTemp,Display,TEXT("NetworkDebugAnimationJoin OK writer=%d start=%.6f"),bFirst,Started);
                return true;
            default: return Fail(TEXT("晚加入阶段无效"));
            }
        }

        bool Production(UGHJourney& Journey, const FGHInventorySnapshot& Bag, URotatingMovementComponent& Motor)
        {
            const auto& J = Journey.State();
            const auto& Workplace = J.Production.Places.Last();
            const auto& Camp = *J.Camp;
            const auto& Hands = Local->Hands();
            const auto Result = Journey.Last().Result;
            const int32 Planks = Bag.Quantity(Inventory::Plank);
            switch (Step)
            {
            case 1:
                if (!Pair.Ready(*Local.Get(),*Peer.Get(),bFirst)) return false;
                return Wait(Journey.Send(A::Harvest),2);
            case 2:
                bWon = Result == R::Success;
                if (!bWon && Result != R::Stale && Result != R::Depleted) return Fail(TEXT("采集裁决异常"));
                if (Bag.Quantity(Inventory::Wood) != Wood + int32(bWon)) return Fail(TEXT("采集归属不符"));
                if (!bWon && Hands.GestureId()) return Fail(TEXT("被拒采集仍播手势"));
                if (Camp.Remaining(EGHAction::Harvest) || (bWon && !Own.Harvest)) return false;
                if (!bFirst && !Camp.IsOperating()) return false;
                // 第二人在同一轮中途加入。第一人完工时轮子必须继续转动。
                Earliest = FPlatformTime::Seconds() + (bFirst ? .2 : .75);
                Step = 3;
                return false;
            case 3: return Wait(Journey.SendDefinition(A::StartRecipe,2001),4);
            case 4:
                if (Result != R::Success || Workplace.Order.Stage != EGHOrder::Running) return Fail(TEXT("开工未获准"));
                if (!Own.Operate || !Camp.IsOperating() || !Motor.IsComponentTickEnabled()) return false;
                Started = Camp.OperationStart();
                Activated = Own.Operate;
                if (Activated != int32(bWon)+1) return Fail(TEXT("开工序号不连续"));
                return Replay(Journey,5);
            case 5:
                if (Result != R::Success || Hands.GestureId() != Activated ||
                    Bag.Quantity(Inventory::Wood) != Wood + int32(bWon) - Workplace.Order.Consumed(Inventory::Wood))
                    return Fail(TEXT("开工重放导致重复扣料或手势"));
                return Wait(Journey.Send(A::Collect),6);
            case 6:
                if (Result != R::NotReady || Planks || Hands.GestureId() != Activated)
                    return Fail(TEXT("过早领取有副作用"));
                if (Workplace.Order.Stage != EGHOrder::Ready || !Other.Operate) return false;
                if (bFirst && (!Camp.IsOperating() || Camp.OperationStart() != Started || !Motor.IsComponentTickEnabled()))
                    return Fail(TEXT("并发工单错误停机或重新起转"));
                Step = 7;
                return false;
            case 7:
                if (Camp.IsOperating() || Motor.IsComponentTickEnabled()) return false;
                return Wait(Journey.Send(A::Collect),8);
            case 8:
                if (Result != R::Success || Planks != 1 || Workplace.Order.Stage != EGHOrder::Collected)
                    return Fail(TEXT("领取产物异常"));
                if (!Own.Pickup) return false;
                return Replay(Journey,9);
            case 9:
                if (Planks != 1 || Hands.GestureId() != Activated+1) return Fail(TEXT("领取回执重播"));
                return Wait(Journey.Send(A::Collect),10);
            case 10:
                if (Result != R::NotReady || Planks != 1 || Hands.GestureId() != Activated+1)
                    return Fail(TEXT("重复领取有副作用"));
                if (!Other.Pickup) return false;
                if (bFirst) return Wait(Journey.Send(A::Mine),11);
                Step = 13;
                return false;
            case 11:
                if (Result == R::Stale) return Wait(Journey.Send(A::Mine),11);
                if (Result != R::Success) return Fail(TEXT("矿点采集未获准"));
                if (!Own.Mine) return false;
                return Wait(Journey.SendDefinition(A::CraftRecipe,2002),12);
            case 12:
                if (Result != R::Success || Planks || Bag.Quantity(Inventory::Metal) != 2)
                    return Fail(TEXT("即时合成材料不符"));
                if (Own.Operate <= Own.Mine) return false;
                Step = 13;
                return false;
            case 13:
                if (!bFirst && (!Other.Mine || Other.Operate <= Other.Mine)) return false;
                UE_LOG(LogTemp,Display,TEXT("NetworkProductionPose OK first=%d won=%d operation=%.3f cue=%d journal=%d inventory=%d"),
                    bFirst,bWon,Started,Hands.GestureId(),J.Revision,Bag.Revision);
                return true;
            default: return Fail(TEXT("无效阶段"));
            }
        }

        bool DebugCase(UGHJourney& Journey, UGHDebugComponent& Service, URotatingMovementComponent& Motor)
        {
            const auto* OrderDurationMs = GH::Debug::Find(TEXT("Crafting.OrderDurationMs"));
            if (!OrderDurationMs) return Fail(TEXT("未找到测试所需的报价参数"));
            const auto& J = Journey.State();
            const auto& Workplace = J.Production.Places.Last();
            const auto& Camp = *J.Camp;
            auto& Store = *Service.Tuning();
            const auto& Seen = bFirst ? Own : Other;
            const auto& Hands = (bFirst ? Local : Peer)->Hands();
            const double Grip = bFirst ? 3.5 : -2.5;
            const double GestureMs = bFirst ? 1200. : 900.;
            const double PeriodMs = bFirst ? 1500. : 750.;
            const auto Matches = [&](double Duration, double Period)
            {
                return FMath::IsNearlyEqual(Seen.Seconds, float(Duration / 1000.)) &&
                    FMath::IsNearlyEqual(Hands.GestureDuration(), Seen.Seconds) &&
                    FMath::IsNearlyEqual(Motor.RotationRate.Pitch, 360000. / Period, 0.01);
            };
            if (!bFirst && (Workplace.Order.Id || Workplace.Order.DurationMs || Workplace.Order.EndTime != 0.))
                return Fail(TEXT("观察端收到他人工单详情"));
            switch (Step)
            {
            case 1:
            {
                const int32 Before = Store.Revision(P::AnimOperateMs);
                Service.Submit({{P::AnimLegFadeStart,100},{P::AnimLegFadeEnd,80},{P::AnimOperateMs,800}});
                if (Service.Last().Status != TEXT("Invalid") || Store.Revision(P::AnimOperateMs) != Before ||
                    Store.HasOverride(P::AnimOperateMs)) return Fail(TEXT("无效动画批次部分应用"));
                if (!Service.Submit({{P::AnimOperateMs,GestureMs},{P::AnimStationLoopMs,PeriodMs},{P::BowGripY,Grip}}) ||
                    !Service.Last().Ok()) return Fail(TEXT("本机调参失败"));
                Service.Submit({{P::AnimOperateMs,850}},Before);
                if (Service.Last().Status != TEXT("Stale") || Store.Get(P::AnimOperateMs) != GestureMs)
                    return Fail(TEXT("过期批次覆盖手势"));
                if (Store.Get(P::BowGripY) != Grip || Store.Revision(P::BowPower) != 0)
                    return Fail(TEXT("本机握弓调整污染射击规则"));
                if (!bFirst)
                {
                    if (Service.Submit({{P::BowPower,30}})) return Fail(TEXT("只读端能改弓箭伤害"));
                    if (Service.Submit({{OrderDurationMs->Id,4500}})) return Fail(TEXT("只读端能改共享规则"));
                    return Wait(Journey.Send(A::Harvest),3);
                }
                Step = 2;
                return false;
            }
            case 2:
                // 等待读端连接并采木后再开工，两端都已设置各自的表现参数。
                if (Camp.Revision < 2) return false;
                if (!Service.Submit({{P::BowPower,28},{P::BowSpeed,4200}}))
                    return Fail(TEXT("未提交弓箭伤害和箭速"));
                return Wait(Journey.SendDefinition(A::StartRecipe,2001),3);
            case 3:
                if (Journey.Last().Result != R::Success) return Fail(TEXT("采集或开工失败"));
                if (!Camp.IsOperating() || !Seen.Operate || !Motor.IsComponentTickEnabled()) return false;
                if (!Matches(GestureMs,PeriodMs)) return Fail(TEXT("初始手势时长或设施周期未隔离"));
                Started = Camp.OperationStart();
                Activated = Seen.Operate;
                Service.Submit({{P::AnimOperateMs,GestureMs+100},{P::AnimStationLoopMs,PeriodMs+250}});
                if (!Service.Last().Ok() || (bFirst && !Service.Submit({{OrderDurationMs->Id,5000}})))
                    return Fail(TEXT("中途修改失败"));
                Step = 4;
                return false;
            case 4:
                if (Store.Get(OrderDurationMs->Id) != 5000. || !Store.Revision(P::BowPower)) return false;
                if (Store.Revision(P::BowPower) != 1 || Store.Get(P::BowPower) != 28. ||
                    Store.Get(P::BowSpeed) != 4200. || Store.Get(P::BowGripY) != Grip)
                    return Fail(TEXT("弓箭规则未整批同步或覆盖了本机握弓位置"));
                if (!Matches(GestureMs,PeriodMs) || Camp.OperationStart() != Started ||
                    (bFirst && Workplace.Order.DurationMs != Store.Baseline(OrderDurationMs->Id)))
                    return Fail(TEXT("调参改变了已启动的工单或动作"));
                Step = 5;
                return false;
            case 5:
                if (Camp.IsOperating() || Motor.IsComponentTickEnabled()) return false;
                Step = 7;
                if (!bFirst) return false;
                if (Workplace.Order.Stage != EGHOrder::Ready) { Step = 5; return false; }
                return Wait(Journey.Send(A::Collect),6);
            case 6:
                if (Journey.Last().Result != R::Success) return Fail(TEXT("首单领取失败"));
                Earliest = FPlatformTime::Seconds()+.25;
                return Wait(Journey.SendDefinition(A::StartRecipe,2001),7);
            case 7:
                if (!Camp.IsOperating() || Seen.Operate <= Activated || !Motor.IsComponentTickEnabled()) return false;
                if (Camp.OperationStart() <= Started || !Matches(GestureMs+100,PeriodMs+250) ||
                    (bFirst && Workplace.Order.DurationMs != 5000)) return Fail(TEXT("下次开工未使用新值"));
                Service.Submit({{P::AnimOperateMs,0,true},{P::AnimStationLoopMs,0,true}});
                if (Store.HasOverride(P::AnimOperateMs) || Store.HasOverride(P::AnimStationLoopMs))
                    return Fail(TEXT("本机复位失败"));
                if (bFirst) Service.Submit({{OrderDurationMs->Id,0,true}});
                Step = 8;
                return false;
            case 8:
                if (Store.HasOverride(OrderDurationMs->Id)) return false;
                if (!Matches(GestureMs+100,PeriodMs+250) || (bFirst && Workplace.Order.DurationMs != 5000))
                    return Fail(TEXT("复位覆盖正在使用的快照"));
                UE_LOG(LogTemp,Display,TEXT("NetworkDebugAnimation OK writer=%d gesture=%.3f rate=%.2f"),
                    bFirst,Seen.Seconds,Motor.RotationRate.Pitch);
                return true;
            default: return Fail(TEXT("调参阶段无效"));
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHProductionPoseNetworkTest, "GalaxyHaven.Network.ProductionPose",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHProductionPoseNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::PoseTests::FRun>(*this,false);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugAnimationJoinTest, "GalaxyHaven.Network.DebugAnimationJoin",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHDebugAnimationJoinTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::PoseTests::FRun>(*this,true);
    Run->bLate = true;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugAnimationNetworkTest, "GalaxyHaven.Network.DebugAnimation",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHDebugAnimationNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::PoseTests::FRun>(*this,true);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
