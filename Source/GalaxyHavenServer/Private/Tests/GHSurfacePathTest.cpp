#include "AI/GHSurfacePath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWorkRoute.h"
#include "AI/GHWorkSlots.h"
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildlife.h"
#include "SmartObjectComponent.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSurfacePathTest, "GalaxyHaven.Server.SurfacePath",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSurfacePathTest::RunTest(const FString&)
{
    using namespace GH::AI;
    const GH::Planet::FPlanetFrame Shifted{FVector(27000., -1200., 46000.)};
    const FVector Top = Shifted.ToWorld(FVector(0., 0., 50.));
    const auto Tangent = Shifted.TangentDelta(Top, Shifted.ToWorld(FVector(3., 4., 25.)));
    const auto SameRay = Shifted.TangentDelta(Top, Shifted.ToWorld(FVector(0., 0., 18.)));
    if (!TestTrue(TEXT("切面步长取决于本星球与目标径向，使用世界厘米"), Tangent &&
        Tangent->Equals(FVector(600., 800., 0.)) && SameRay && SameRay->IsZero() &&
        !Shifted.TangentDelta(Top, Shifted.CenterCm) &&
        !Shifted.TangentDelta(Top, Shifted.ToWorld(FVector(1., 0., 0.))) &&
        !Shifted.TangentDelta(Top, Shifted.ToWorld(FVector(0., 0., -1.))))) return false;

    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("专用服世界"), World)) return false;
    auto* Wildlife = World->GetSubsystem<UGHWildlife>();
    auto* Game = World->GetGameState<AGHGalaxyGameState>();
    if (!TestTrue(TEXT("家园和野兽服务就绪"), Game && Wildlife)) return false;

    return GH::PlanetTests::OnStage(*this, *World, [this, World, Game, Wildlife](AGHHomeScene* Scene, FVector Origin)
    {
        auto* Replacement = World->SpawnActor<AGHHomeScene>();
        auto* Beast = World->SpawnActor<AGHWildBeast>(Origin - FVector(420,0,0), FRotator::ZeroRotator);
        auto* Controller = World->SpawnActor<APlayerController>();
        auto* Player = World->SpawnActor<AGHExplorerCharacter>(Origin + FVector(420,0,0), FRotator::ZeroRotator);
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Player, Controller, Beast, Replacement})
                if (IsValid(Actor)) Actor->Destroy();
        };
        if (!TestTrue(TEXT("创建寻路场景"), Scene && Replacement && IsValid(Beast) && Controller && Player)) return false;
        Controller->Possess(Player);
        const auto Box = [&](FVector Center, FVector Extent, bool bFloor = false)
        {
            auto* Shape = NewObject<UBoxComponent>(Scene);
            Shape->SetMobility(EComponentMobility::Static);
            Shape->InitBoxExtent(Extent);
            Shape->SetWorldLocation(Origin + Center);
            Shape->SetCollisionObjectType(bFloor ? ECC_WorldStatic : ECC_WorldDynamic);
            Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Shape->SetCollisionResponseToAllChannels(ECR_Block);
            if (bFloor) Shape->ComponentTags.Add(TEXT("HomeSurface"));
            Shape->RegisterComponent();
            return Shape;
        };
        auto* Floor = Box({0,0,-AGHWildBeast::BodyHeight - 10.}, {2000,2000,10}, true);
        // 共用这块地面，给人形角色的直线通道放一个障碍。夹具按切向输入逐步扫掠到下一点。
        {
            const FVector Site(1000., 400., -AGHWildBeast::BodyHeight);
            auto* Station = World->SpawnActor<AGHFieldStation>(Origin + Site, FRotator::ZeroRotator);
            if (!TestNotNull(TEXT("绕障工位"), Station)) return false;
            auto* Block = Box(FGHWorkSlots::WorkPoint(*Station) - Origin + FVector(0, -140, 80), {12,12,80});
            FGHWorkSlots Slots;
            FWorkRoute Approach;
            auto* Walker = Approach.Spawn(*Station);
            ON_SCOPE_EXIT
            {
                Slots.Reset();
                if (IsValid(Walker)) Walker->Destroy();
                if (IsValid(Block)) Block->DestroyComponent();
                Station->Destroy();
            };
            if (!TestTrue(TEXT("直达受阻，改走侧面"), Walker && Approach.Probes == 2)) return false;
            const FVector Start = Walker->GetActorLocation();
            Walker->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
            const auto Follow = [&]
            {
                for (int32 I = 0; I < 80; ++I)
                {
                    const auto Step = Approach.Advance(*Walker, .02f);
                    if (Step != FWorkRoute::EStep::Moving) return Step == FWorkRoute::EStep::Arrived;
                    Walker->AddActorWorldOffset(Walker->ConsumeMovementInputVector() * 8., true);
                }
                return false;
            };
            const auto Occupy = [&]
            {
                if (!Follow() || !FGHWorkSlots::Arrived(*Station, *Walker)) return false;
                const auto Claim = Slots.TryOccupy(*Station, *Walker);
                if (!Claim) return false;
                const auto* Slot = Station->FindComponentByClass<USmartObjectComponent>();
                const bool bHeld = Slots.IsOccupied(*Claim, *Station, *Walker) && Slot &&
                    Slot->GetComponentLocation().Equals(Approach.Goal, .01);
                Slots.Release(*Claim);
                return bHeld;
            };
            if (!TestTrue(TEXT("默认操作位距站心 150 厘米，绕障到站后可实际占用"),
                Approach.Goal.Equals(Origin + Site - FVector(0, 150, 0)) && Occupy())) return false;
            Approach.ReturnHome();
            if (!TestTrue(TEXT("绕障返回出发处"), Follow() && Walker->GetActorLocation().Equals(Start, 40.) &&
                Approach.Probes == 2)) return false;

            // 不清空工位表，验证调参后原有的空闲槽位会随新站位更新。
            auto* Tuning = World->GetSubsystem<UGHDebugTuning>();
            if (!TestNotNull(TEXT("工位调参"), Tuning)) return false;
            const auto Reach = Tuning->Baseline(EGHParam::CampReach);
            ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::CampReach, Reach); };
            Walker->Destroy();
            Block->DestroyComponent();
            Approach = {};
            Tuning->SetBaseline(EGHParam::CampReach, 50.);
            Walker = Approach.Spawn(*Station);
            if (!TestTrue(TEXT("交互距离低于胶囊半高，不派工也不探路"), !Walker && !Approach.Probes)) return false;
            Tuning->SetBaseline(EGHParam::CampReach, 110.);
            Walker = Approach.Spawn(*Station);
            if (!TestNotNull(TEXT("短交互距离仍有可行路线"), Walker)) return false;
            // 同步夹具没有物理帧，模拟胶囊落地，保留两厘米离地间隙。
            Walker->AddActorWorldOffset(FVector(0, 0, 2. - GH::Planet::GroundClearanceCm), true);
            Walker->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
            if (!TestTrue(TEXT("短距离派工采用新站位并通过实际交互检查"),
                Station->ReachCm() == 110. && Occupy() && Station->InReach(*Walker))) return false;
        }
        // 两段墙在领地内只留 Y=150～490 的缺口，不能从墙尾绕行。
        Box({0,-600,0}, {10,750,150});
        Box({0,990,0}, {10,500,150});
        Beast->SetPhase(EGHWildPhase::Return);
        FPathQuery Query;
        Query.Stamp.Scene = Scene;
        Query.Stamp.TerrainRevision = Game->Planet().Revision();
        Query.Stamp.BuildingRevision = Game->Planet().Structures().Revision();
        Query.Stamp.Beast = Beast;
        Query.Stamp.Encounter = Beast->Encounter();
        Query.Stamp.RequestId = 1;
        Query.StartCm = Beast->GetActorLocation();
        Query.Goal.CenterCm = Query.HomeCm = Origin + FVector(420,0,0);
        Query.LeashCm = 1050.;
        Query.NodeBudget = 1;
        auto Remote = Query;
        Remote.Goal.CenterCm += FVector(20000., 0., 0.);
        const auto Pending = FindRoute(Remote);
        TestTrue(TEXT("未安装远区先返回等待，不阻塞本地路径"), Pending.Status == EPathStatus::Pending &&
            Pending.PendingArea.IsValid && Pending.PointsCm.IsEmpty());
        FWildCostStep Sample;
        const auto Limited = FindRoute(Query, &Sample);
        TestTrue(TEXT("预算耗尽不等同于无路，不返回半条路线"), Limited.Status == EPathStatus::BudgetExceeded &&
            Limited.Expanded <= Query.NodeBudget && Limited.PointsCm.IsEmpty());
        Query.NodeBudget = 512;
        const auto Route = FindRoute(Query, &Sample);
        TestTrue(TEXT("截断和成功各计一次，扩展节点和实际扫掠累计"), Sample.Requests == 2 &&
            Sample.Budget == 1 && !Sample.Stale && Sample.Expanded == Limited.Expanded + Route.Expanded && Sample.Sweeps > 0);
        if (!TestTrue(TEXT("能在预算内绕至长墙缺口"), Route.Status == EPathStatus::Found &&
            !Route.PointsCm.IsEmpty() && Route.Expanded <= Query.NodeBudget && Route.Stamp.RequestId == 1)) return false;
        FVector Previous = Query.StartCm;
        bool bCrossed = false;
        for (const FVector& Next : Route.PointsCm)
        {
            if (Previous.X < Origin.X && Next.X >= Origin.X)
            {
                const double Y = FMath::Lerp(Previous.Y, Next.Y, (Origin.X - Previous.X) / (Next.X - Previous.X)) - Origin.Y;
                TestTrue(TEXT("穿过缺口时保留兽体净空"), Y >= 150. + Query.ClearanceCm && Y <= 490. - Query.ClearanceCm);
                bCrossed = true;
            }
            Previous = Next;
        }
        TestTrue(TEXT("路线到达墙另一侧，搜索不试移野兽"), bCrossed && Beast->GetActorLocation().Equals(Query.StartCm, .05));
        auto* Center = Box({420,0,0}, {8,8,150});
        auto Home = Query;
        Home.Goal.Type = EWildGoal::Home;
        const auto ReturnRoute = FindRoute(Home);
        TestTrue(TEXT("巢心被占据仍可回到巢区，精确站位不能穿过障碍"),
            ReturnRoute.Status == EPathStatus::Found && !ReturnRoute.PointsCm.IsEmpty() &&
            FVector::Dist(ReturnRoute.PointsCm.Last(), Query.HomeCm) < WildHomeRange &&
            FindRoute(Query).Status != EPathStatus::Found);
        Center->DestroyComponent();
        Home.StartCm = Home.HomeCm;
        const auto AtHome = FindRoute(Home);
        TestTrue(TEXT("已在巢心无需选择方向或生成路点"), AtHome.Status == EPathStatus::Found &&
            AtHome.PointsCm.IsEmpty() && !AtHome.Expanded);

        const auto Follow = [&](const FPathResult& Plan, uint64 RequestId)
        {
            UGHWildlife::FWalker Walker;
            Walker.Beast = Beast;
            Walker.Home = Query.HomeCm;
            Walker.Navigation.LastRequestId = RequestId;
            auto& Task = Walker.Navigation.Task.Emplace(FNavTask{Plan.Stamp, Query.Goal, Walker.Home, Query.LeashCm});
            Task.State.Set<FFollowing>({Plan.PointsCm});
            UGHWildlife::FStepContext Frame{Walker, *Beast, {}, 0., nullptr};
            Frame.SetPosition(Beast->GetActorLocation());
            Frame.Leash = Query.LeashCm;
            return Wildlife->FollowRoute(Frame, Query.Goal, 32.);
        };
        const auto Stale = [&](const FPathResult& Plan, uint64 RequestId = 1)
        {
            return Follow(Plan, RequestId) == EStep::Stale && Beast->GetActorLocation().Equals(Query.StartCm, .05);
        };
        TestTrue(TEXT("新请求替代旧路线"), Stale(Route, 2));
        auto Old = Route;
        ++Old.Stamp.TerrainRevision;
        TestTrue(TEXT("地表修订变化拒绝旧路线"), CheckPathStamp(Old.Stamp) == EPathReject::Terrain && Stale(Old));
        Old = Route;
        ++Old.Stamp.BuildingRevision;
        TestTrue(TEXT("原址重建后拒绝旧路线"), CheckPathStamp(Old.Stamp) == EPathReject::Building && Stale(Old));
        Old = Route;
        ++Old.Stamp.Encounter;
        TestTrue(TEXT("野兽换代拒绝旧路线"), CheckPathStamp(Old.Stamp) == EPathReject::Encounter && Stale(Old));
        {
            TGuardValue<TWeakObjectPtr<AGHHomeScene>> Reopened(Game->Planet().HomeScene, Replacement);
            TGuardValue<TWeakObjectPtr<AGHHomeScene>> Bound(Wildlife->Scene, Replacement);
            TGuardValue<FWildCostStep*> Window(Wildlife->Cost, &Sample);
            const int32 Sweeps = Sample.Sweeps;
            TestTrue(TEXT("新旧场景版本相同也不能复用路线"), Stale(Route) && FindRoute(Query, &Sample).Status == EPathStatus::Stale);
            TestTrue(TEXT("缓存失效与新请求过期分别累计，不再执行扫掠"), Sample.Invalidated == 1 &&
                Sample.Requests == 3 && Sample.Stale == 1 && Sample.Budget == 1 && Sample.Sweeps == Sweeps);
        }
        const auto Step = Follow(Route, 1);
        const double Distance = FVector::Dist(Query.StartCm, Beast->GetActorLocation());
        TestTrue(TEXT("有效路线只按本步速度推进"), Step == EStep::Applied && Distance > 0. && Distance <= 32.1);
        Beast->SetActorLocationAndRotation(Query.StartCm, FRotator::ZeroRotator);

        // 从普通回程开始，直到受阻、请求、穿过缺口。使用相同槽位逐步消耗整条路线。
        TGuardValue<int32> Budget(Wildlife->RemainingRouteNodes, UGHWildlife::MaxRouteNodes);
        UGHWildlife::FWalker Walker;
        Walker.Beast = Beast;
        Walker.Home = Query.HomeCm;
        const auto GoHome = [&](double Now, int32 Nodes = UGHWildlife::MaxRouteNodes)
        {
            Wildlife->RemainingRouteNodes = Nodes;
            UGHWildlife::FStepContext Frame{Walker, *Beast, {}, Now, nullptr};
            Frame.SetPosition(Beast->GetActorLocation());
            Frame.Leash = Query.LeashCm;
            Frame.Observation.Phase = EGHWildPhase::Return;
            return Wildlife->Navigate(Frame, DecideWild(Frame.Observation, {}), 32.);
        };
        for (int32 I = 0; I < 80 && FVector::Dist(Beast->GetActorLocation(), Walker.Home) >= 160.; ++I)
            GoHome(I * .1);
        TestTrue(TEXT("回巢受阻后主动寻路并穿过缺口"), Walker.Navigation.LastRequestId > 0 &&
            FVector::Dist(Beast->GetActorLocation(), Walker.Home) < 160.);
        Beast->SetActorLocationAndRotation(Query.StartCm, FRotator::ZeroRotator);
        Beast->SetPhase(EGHWildPhase::Chase, Player);
        Query.Stamp.Target = FGHActorIntent(*Player);
        auto Attack = Query;
        Attack.Goal = {EWildGoal::Bite, Player->GetActorLocation(), 220.};
        auto* Fence = Box({390,0,0}, {10,50,140});
        Fence->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
        const auto Bite = FindRoute(Attack);
        TestTrue(TEXT("透明障碍挡住玩家脚下时，路线止于可见、可咬的位置"),
            Bite.Status == EPathStatus::Found && !Bite.PointsCm.IsEmpty() &&
            Beast->HasSightFrom(Bite.PointsCm.Last(), *Player, Attack.Goal.BiteRangeCm) &&
            FVector::Dist(Bite.PointsCm.Last(), Attack.Goal.CenterCm) > WildClearance);
        {
            UGHWildlife::FWalker Tracking;
            Tracking.Beast = Beast;
            Tracking.Home = Query.HomeCm;
            auto& Nav = Tracking.Navigation;
            Nav.LastRequestId = Bite.Stamp.RequestId;
            auto& Task = Nav.Task.Emplace(FNavTask{Bite.Stamp, Attack.Goal, Tracking.Home, Attack.LeashCm});
            Task.State.Set<FFollowing>({Bite.PointsCm});
            UGHWildlife::FStepContext Frame{Tracking, *Beast, {}, 8., nullptr};
            Frame.SetPosition(Beast->GetActorLocation());
            Frame.Leash = Attack.LeashCm;
            Frame.Observation.Phase = EGHWildPhase::Chase;
            Frame.Observation.bCanPursue = true;
            Frame.Observation.Focus = *Attack.Stamp.Target;
            Frame.Observation.PursuitPoint = Attack.Goal.CenterCm;
            const auto Memory = DecideWild(Frame.Observation, EGHWildChoice::Pursue);
            const auto Lost = Wildlife->Navigate(Frame, Memory, 32.);
            TestTrue(TEXT("失去目击后，即使记忆坐标相同也不能继续消费攻击站位"),
                Lost == EStep::Stale && Frame.NavEvent.Reject == EPathReject::Goal &&
                Beast->GetActorLocation().Equals(Query.StartCm, .05));
        }
        Fence->DestroyComponent();
        TArray<UBoxComponent*> Cover{
            Box({360,0,0}, {5,65,140}), Box({480,0,0}, {5,65,140}),
            Box({420,60,0}, {65,5,140}), Box({420,-60,0}, {65,5,140})};
        TestTrue(TEXT("被完全遮挡时，进入攻击范围不算可咬"), FindRoute(Attack).Status != EPathStatus::Found);
        for (auto* Panel : Cover) Panel->DestroyComponent();
        Attack.Goal.CenterCm.X += 50.;
        TestTrue(TEXT("攻击站位不能用过期坐标查询"), FindRoute(Attack).Reject == EPathReject::Goal);
        auto Pursuit = FindRoute(Query);
        if (!TestTrue(TEXT("追击路线携带目标生命"), Pursuit.Status == EPathStatus::Found && Pursuit.Stamp.Target))
            return false;
        ++Pursuit.Stamp.Target->Control;
        TestTrue(TEXT("同一生命的旧控制期路径失效"),
            CheckPathStamp(Pursuit.Stamp) == EPathReject::Target && Stale(Pursuit));
        --Pursuit.Stamp.Target->Control;
        ++Pursuit.Stamp.Target->Life;
        TestTrue(TEXT("目标换代前的路线不再推进"),
            CheckPathStamp(Pursuit.Stamp) == EPathReject::Target && Stale(Pursuit));

        // 补齐缺口并围住起点，保证可达区域有限，搜索能在预算内穷尽。
        Box({0,320,0}, {10,170,150});
        Box({-340,250,0}, {340,10,150});
        Box({-340,-250,0}, {340,10,150});
        Box({-680,0,0}, {10,250,150});
        const auto Sealed = FindRoute(Query);
        TestTrue(TEXT("封闭空间不穿墙或换点"), Sealed.Status == EPathStatus::NoPath &&
            Sealed.PointsCm.IsEmpty() && Beast->GetActorLocation().Equals(Query.StartCm, .05));
        Beast->SetPhase(EGHWildPhase::Return);
        Walker.Navigation.Reset();
        for (int32 I = 0; I < 25; ++I) GoHome(9., 0);
        TestTrue(TEXT("本步搜索额度用完时仍可普通移动，受阻后只排队"), Walker.Navigation.Waiting() &&
            !Walker.Navigation.Task->Stamp.RequestId && Beast->GetActorLocation().X > Query.StartCm.X);
        for (int32 I = 0; I < 30; ++I) GoHome(10.);
        const uint64 First = Walker.Navigation.LastRequestId;
        TestTrue(TEXT("封闭区域无路后进入退避"), Walker.Navigation.Task &&
            Walker.Navigation.Task->State.IsType<FBackoff>());
        for (int32 I = 0; I < 10; ++I) GoHome(10.1);
        TestTrue(TEXT("同一目标同一版本不逐步重建图"), Walker.Navigation.LastRequestId == First);
        GoHome(12.);
        TestTrue(TEXT("重试间隔到期可再申请"), Walker.Navigation.LastRequestId > First);

        // 一步跨 180 cm，起点和落点都能站立，中间有一段 100 cm 的断层。
        Beast->SetActorLocationAndRotation(Query.StartCm, FRotator::ZeroRotator);
        Floor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Box({-580,0,-AGHWildBeast::BodyHeight - 10.}, {200,200,10}, true);
        Box({-180,0,-AGHWildBeast::BodyHeight - 10.}, {100,200,10}, true);
        const FTraversalContext Surface{*World, Walker.Home, Query.LeashCm};
        for (const auto Use : {ESurfaceUse::Plan, ESurfaceUse::Walk, ESurfaceUse::Push})
            TestTrue(TEXT("探路、实走与击退均不能一步跨越断层"),
                TraceSegment(Surface, Query.StartCm, FVector::ForwardVector, 180., Use).IsType<FTraceFailure>() &&
                Beast->GetActorLocation().Equals(Query.StartCm, .05));
        return true;
    });
}
#endif
