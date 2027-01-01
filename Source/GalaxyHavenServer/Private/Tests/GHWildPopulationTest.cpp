#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetInstance.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "AI/GHSurfaceTraversal.h"
#include "Tests/AutomationCommon.h"

namespace
{
    // 固定初始站位，沿台地到山口每米采样。复用正式视线和发现距离，不推进巡游。
    struct FTrailSurvey
    {
        int32 Runs = 0, Missed = 0, Visible = 0;
        double FirstRange = 0., FirstWalk = 0.;

        bool Sample(AGHPlanetCharacter& Player, TConstArrayView<FVector> Path,
            TConstArrayView<AGHWildBeast*> Beasts, double Range)
        {
            const auto Coordinates = GH::Planet::FrameFor(Player.GetWorld());
            double Walk = 0., Seen = -1., Detected = -1.;
            for (int32 I = 0; I < Path.Num(); ++I)
            {
                const FVector Up = Coordinates.UpAt(Path[I]);
                if (!Player.SetActorLocationAndRotation(Path[I], FRotationMatrix::MakeFromZ(Up).Rotator()) ||
                    !Player.GetActorLocation().Equals(Path[I], .1)) return false;
                if (Detected >= 0.) continue;
                if (I) Walk += FVector::Dist(Path[I], Path[I - 1]) / 100.;
                double Nearest = TNumericLimits<double>::Max();
                for (const auto* Beast : Beasts)
                {
                    const double D = FVector::Dist(Path[I], Beast->GetActorLocation());
                    if (D < Nearest && Beast->HasSight(Player, D + .1)) Nearest = D;
                }
                if (Seen < 0. && Nearest < TNumericLimits<double>::Max()) Seen = Nearest / 100.;
                if (Nearest <= Range) Detected = Walk;
            }
            ++Runs;
            if (Seen >= 0.)
            {
                ++Visible;
                FirstRange += Seen;
            }
            if (Detected < 0.) ++Missed;
            else FirstWalk += Detected;
            return true;
        }

        void Report(const TCHAR* Mode, uint32 Seed, int32 Count) const
        {
            UE_LOG(LogTemp, Display, TEXT("WildSurvey mode=%s seed=%u count=%d runs=%d visible=%d firstRangeM=%.2f missed=%d firstWalkM=%.2f"),
                Mode, Seed, Count, Runs, Visible, Visible ? FirstRange / Visible : -1.,
                Missed, Runs > Missed ? FirstWalk / (Runs - Missed) : -1.);
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildPopulationTest, "GalaxyHaven.Server.WildPopulation",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWildPopulationTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& C : GEngine->GetWorldContexts())
        if (C.World() && C.World()->GetNetMode() == NM_DedicatedServer) World = C.World();
    auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!TestTrue(TEXT("空服加载实际地表"), Game && Game->Planet().Terrain() &&
        !Game->Planet().Scene() && Game->Planet().Open())) return false;
    const double Started = FPlatformTime::Seconds();
    const auto FirstHome = MakeShared<TOptional<FVector>>();
    const auto Run = [this, World, Game, Started, FirstHome]
    {
        auto& Home = Game->Planet();
        auto* Scene = Home.Scene();
        const auto& Coordinates = Home.Frame();
        const auto Field = Home.Terrain();
        const auto Trail = Field->ApproachTrail();
        bool bReady = Scene && Scene->IsReady();
        if (bReady)
        {
            // 排名覆盖整球，实地用例只需要台地、外围巢、山口和球心附近的碰撞。
            bReady &= Scene->EnsureArea(FBox::BuildAABB(Coordinates.ToWorld(Field->Landmarks().Plateau), FVector(6500.)), 0.);
            for (const auto& P : Trail)
                bReady &= Scene->EnsureMovement(Coordinates.ToWorld(P),
                    Coordinates.ToWorld(P.GetSafeNormal() * (Field->OuterRadius() + 1.)), 900.);
            bReady &= Scene->EnsureArea(FBox::BuildAABB(Coordinates.CenterCm, FVector(500.)), 0.);
        }
        if (!bReady && Scene && (Scene->IsLoading() || Scene->IsReady()) &&
            FPlatformTime::Seconds() - Started < 90.) return false;
        ON_SCOPE_EXIT { Home.Close(); };
        auto* AI = World->GetSubsystem<UGHWildlife>();
        if (!TestTrue(TEXT("试验区加载完成，空服尚未开始首批"), bReady && AI && AI->Habitat.Get() == &Home && AI->IsCurrent(Scene) &&
            AI->Herd.IsEmpty() && !AI->PlacementRound))
            return true;

        if (!TestTrue(TEXT("主路完整覆盖台地至山口"), Trail.Num() >= 2 &&
            Trail[0] == Field->Landmarks().Plateau && Trail.Last() == Field->Landmarks().Pass)) return true;
        const auto Path = GH::Planet::SampleWalkablePath(*World, Trail);
        if (!TestTrue(TEXT("主路从起点到终点可连续通过"), Path.Num() >= 2 &&
            Coordinates.UpAt(Path[0]).Equals(Trail[0].GetSafeNormal(), 1.e-5) &&
            Coordinates.UpAt(Path.Last()).Equals(Trail.Last().GetSafeNormal(), 1.e-5))) return true;
        const FRotator StartPose = FRotationMatrix::MakeFromZ(Coordinates.UpAt(Path[0])).Rotator();
        auto* Player = World->SpawnActor<AGHExplorerCharacter>(Path[0], StartPose);
        auto* Controller = World->SpawnActor<APlayerController>();
        ON_SCOPE_EXIT
        {
            if (IsValid(Player)) Player->Destroy();
            if (IsValid(Controller)) Controller->Destroy();
        };
        if (!TestTrue(TEXT("创建路线观察者"), Player && Controller)) return true;
        Controller->Possess(Player);
        if (!TestTrue(TEXT("登记真实玩家需求"), Scene->UpdateDemand() && Scene->HasObserver(Path[0], false))) return true;
        const auto AtStart = [&]
        {
            return TestTrue(TEXT("观察者实际到达台地起点"), Player->IsPlayerControlled() &&
                Player->Health() > 0 && Player->SetActorLocationAndRotation(Path[0], StartPose) &&
                Player->GetActorLocation().Equals(Path[0], .1));
        };
        const double Detection = AI->HomeDetectionCm();
        auto* Wall = NewObject<UBoxComponent>(Scene);
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
        Wall->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Wall->RegisterComponent();

        const auto SetWall = [&](FVector Center, double Extent, ECollisionChannel Type)
        {
            Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Wall->SetWorldLocation(Center);
            Wall->SetBoxExtent(FVector(Extent));
            Wall->SetCollisionObjectType(Type);
            Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        };
        const auto Reset = [&](int32 Count)
        {
            for (const auto& Walker : AI->Herd)
                if (Walker.Beast.IsValid()) Walker.Beast->Destroy();
            AI->Herd.Reset();
            AI->Herd.SetNum(Count);
            return AtStart();
        };
        const auto Fill = [&]
        {
            GH::AI::FPlacementBatch B;
            AI->PrepareBatch(B, World->GetTimeSeconds());
            for (int32 I = 0; I < AI->Herd.Num(); ++I) AI->ReserveSite(I, B);
            for (int32 I = 0; I < AI->Herd.Num(); ++I) AI->UpdateActivity(I, World->GetTimeSeconds());
            return B;
        };
        const auto Survey = [&](FTrailSurvey& Stats)
        {
            TArray<AGHWildBeast*> Beasts;
            for (const auto& W : AI->Herd)
                if (W.Beast.IsValid()) Beasts.Add(W.Beast.Get());
            return TestTrue(TEXT("仅现场实体参与主路视线检查"),
                !Beasts.IsEmpty() && Stats.Sample(*Player, Path, Beasts, Detection));
        };

        // 正式首批只由玩家入场驱动一次。后续固定数量、变换排名轮次的对照不混入首批统计。
        if (!AtStart()) return true;
        AI->Advance();
        FTrailSurvey Initial;
        if (!TestTrue(TEXT("玩家入场触发第零轮首批"), AI->PlacementRound == 1 && !AI->Herd.IsEmpty()) ||
            !Survey(Initial)) return true;
        Initial.Report(TEXT("initial"), Field->WildlifeSeed(), AI->Herd.Num());
        int32 Distant = 0;
        for (const auto& Walker : AI->Herd)
        {
            if (!TestTrue(TEXT("远近巢位均使用本星群落"),
                Game->Catalogs().Monsters().WildMonsterIds.Contains(Walker.MonsterId) && Walker.SiteId >= 0)) return true;
            if (!Scene->HasObserver(Walker.Home, false))
            {
                ++Distant;
                if (!TestFalse(TEXT("远端巢心不创建实体"), Walker.Beast.IsValid())) return true;
            }
        }
        if (!TestTrue(TEXT("首批含休眠区域"), Distant > 0)) return true;

        constexpr int32 Runs = 20;
        for (const int32 Count : {20, 30, 64})
        {
            FTrailSurvey Natural;
            for (const bool bBlocked : {false, true})
            {
                if (bBlocked) SetWall(Coordinates.CenterCm, AI->Radius * 2., ECC_PhysicsBody);
                TArray<double> Times;
                int32 Selected = 0, TrailChecks = 0, Created = 0;
                for (int32 Round = 0; Round < Runs; ++Round)
                {
                    if (!Reset(Count)) return true;
                    AI->PlacementRound = Round + 1;
                    const auto B = Fill();
                    const auto& S = B.Stats;
                    Times.Add(S.Elapsed * 1000.);
                    Selected += S.Selected;
                    TrailChecks += S.TrailChecks;
                    int32 Local = 0, Entities = 0;
                    for (const auto& W : AI->Herd)
                    {
                        const bool bNear = Scene->HasObserver(W.Home, false);
                        Local += bNear;
                        Entities += W.Beast.IsValid();
                        if (!TestTrue(TEXT("封锁不改变天然名额，远处不建实体"),
                            W.SiteId >= 0 && W.MonsterId && (!W.Beast.IsValid() || (bNear && !bBlocked)))) return true;
                    }
                    Created += Entities;
                    if (!TestTrue(TEXT("天然名额、视线预算与活动数量分别统计"),
                        !S.Invalid && S.TrailChecks <= 4 && S.Selected == Count && Local > 0 &&
                        (bBlocked ? Entities == 0 : Entities > 0))) return true;
                    if (!bBlocked && !Survey(Natural)) return true;
                }
                Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Times.Sort();
                UE_LOG(LogTemp, Display, TEXT("WildPlacementCost seed=%u count=%d blocked=%d runs=%d selected=%d trailChecks=%d created=%d p50ms=%.3f p95ms=%.3f maxms=%.3f"),
                    Field->WildlifeSeed(), Count, int32(bBlocked), Runs, Selected, TrailChecks, Created,
                    Times[9], Times[18], Times.Last());
            }
            Natural.Report(TEXT("static-rerank"), Field->WildlifeSeed(), Count);
        }

        using GH::AI::ESpawnReject;
        using GH::Planet::ETool;
        if (!Reset(1)) return true;
        {
            TGuardValue<bool> Target(AI->bArcheryTest, true);
            const auto Seed = AI->Random.GetCurrentSeed();
            if (!TestTrue(TEXT("缺少指定玩家时不消耗随机数或生成随机靶位"),
                !AI->PlaceFixture(0, nullptr) && !AI->Herd[0].Beast.IsValid() &&
                AI->Random.GetCurrentSeed() == Seed)) return true;
        }
        AI->PlacementRound = 0;
        if (!TestTrue(TEXT("地形用例单独建巢"), Fill().Stats.Selected == 1 && AI->Herd[0].Beast.IsValid())) return true;
        {
            auto& Slot = AI->Herd[0];
            auto* Animal = Slot.Beast.Get();
            const FVector Base = Animal->GetActorLocation();
            const FVector Up = Coordinates.UpAt(Base);
            const FVector FootM = Coordinates.ToLocal(Base - Up * AGHWildBeast::BodyHeight);
            const FVector PassM = Field->Landmarks().Pass;
            const FVector PassUp = PassM.GetSafeNormal();
            const auto ProbePass = [&]
            {
                return AI->ProbeSurface(PassUp, FVector::ForwardVector, UGHWildlife::ESpawnSite::Fixture);
            };
            const auto Protected = ProbePass();
            if (!TestTrue(TEXT("山口原地面位于主路保护区"), Protected.IsType<ESpawnReject>() &&
                Protected.Get<ESpawnReject>() == ESpawnReject::Reserved)) return true;

            // 只编辑本次测试的地形副本。提前退出也必须换回原地形，重建所有受影响的碰撞。
            const auto Saved = Home.HomeTerrain;
            TArray<FIntVector> Dirty;
            Home.HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(*Saved);
            ON_SCOPE_EXIT
            {
                Home.HomeTerrain = Saved;
                Scene->RefreshTerrain(Dirty);
                FVector Restored;
                const auto Pass = GH::Planet::SampleWalkablePath(*World, {PassM});
                TestTrue(TEXT("原巢和山口的地表碰撞均已恢复"), Scene->IsReady() &&
                    GH::AI::Ground(*World, Coordinates, Up, (Field->OuterRadius() + 1.) * 100., FootM.Size() * 100. - 100.,
                        Restored) && Restored.Equals(Base, .1) &&
                    Pass.Num() == 1 && Pass[0].Equals(Path.Last(), .1));
            };
            const auto Edit = [&](ETool Tool, FVector PointM, double RadiusCm)
            {
                GH::Planet::FTerrainBrush Brush(Tool);
                Brush.BaseRadiusCm = RadiusCm;
                const auto Changed = Home.HomeTerrain->Apply(Brush, PointM, -PointM.GetSafeNormal());
                Dirty.Append(Changed);
                Scene->RefreshTerrain(Changed);
                return !Changed.IsEmpty() && Scene->IsReady();
            };
            const auto Revive = [&]
            {
                const int32 Before = Animal->Encounter();
                Animal->HitPoints = 0;
                Animal->SetPhase(EGHWildPhase::Down);
                Animal->PhaseStart -= Animal->PhaseDuration + .1;
                AI->Simulate(Slot, {});
                return Animal->Encounter() == Before + 1 && Animal->Health() == Animal->HealthLimit() &&
                    Animal->GetActorLocation().Equals(Slot.Home, .1);
            };
            FVector Raised;
            if (!TestTrue(TEXT("原方向地面升高超过一步时重绑到新地面"), Edit(ETool::Fill, FootM - Up * 2.1, 300.) &&
                GH::AI::Ground(*World, Coordinates, Up, (Home.Terrain()->OuterRadius() + 1.) * 100., FootM.Size() * 100.,
                    Raised) && (Raised - Base).Dot(Up) > GH::AI::MaxStepHeight &&
                Revive() && Slot.Home.Equals(Raised, .1))) return true;
            if (!TestTrue(TEXT("挖空原巢地表"), Edit(ETool::Dig, FootM - Up, 300.))) return true;
            const auto Hole = AI->ProbeSpawn(Up, FVector::ForwardVector, Animal);
            if (!TestTrue(TEXT("失去支撑后重绑到邻近地面"), Hole.IsType<ESpawnReject>() &&
                Hole.Get<ESpawnReject>() == ESpawnReject::Support && Revive() &&
                FVector::Dist(Slot.Home, Raised) > 200.)) return true;

            // 同一方向，天然脚点仍在保护区，填土后的真实脚点已超过主路保护半径。
            if (!TestTrue(TEXT("填高山口地表"), Edit(ETool::Fill, PassM, 600.))) return true;
            const auto Summit = ProbePass();
            if (!TestTrue(TEXT("保护区按实际脚点重新判断"), Field->IsReserved(PassM) &&
                Summit.IsType<GH::AI::FSpawnPose>() && !Field->IsReserved(
                    Coordinates.ToLocal(Summit.Get<GH::AI::FSpawnPose>().CenterCm - PassUp * AGHWildBeast::BodyHeight))))
                return true;
        }

        if (!Reset(20)) return true;
        AI->PlacementRound = 0;
        if (!TestTrue(TEXT("首槽在外围实际出生"), Fill().Stats.Selected == 20 && AI->Herd[0].Beast.IsValid())) return true;
        auto& W = AI->Herd[0];
        auto* Beast = W.Beast.Get();
        const FVector Original = Beast->GetActorLocation();
        W.Home = Original;
        const int32 Definition = Beast->MonsterId();
        TestFalse(TEXT("不得重放活体"), AI->TryRespawn(W));
        TestFalse(TEXT("不得重复创建"), AI->CommitBirth(0, Definition, {Original, FVector::ForwardVector}));
        const auto Down = [&]
        {
            Beast->HitPoints = 0;
            Beast->SetPhase(EGHWildPhase::Down);
            AI->Simulate(W, {});
            TestTrue(TEXT("倒地期不提前复活"), !Beast->Health() && W.RetryAt == 0.);
            Beast->PhaseStart -= Beast->PhaseDuration + .1;
        };
        Down();
        SetWall(Original, 1500., ECC_PhysicsBody);
        AI->Simulate(W, {});
        TestTrue(TEXT("完全封锁保持代次和旧巢"), Beast->Encounter() == 1 && !Beast->Health() &&
            W.Home == Original && W.RetryAt > World->GetTimeSeconds());
        SetWall(Original, 50., ECC_PhysicsBody);
        AI->Simulate(W, {});
        TestEqual(TEXT("未到冷却不重试"), Beast->Encounter(), 1);
        W.RetryAt = 0.;
        AI->Simulate(W, {});
        TestTrue(TEXT("临时占位只移动实体"), Beast->Encounter() == 2 && Beast->Health() == Beast->HealthLimit() &&
            W.Home == Original && FVector::Dist(Beast->GetActorLocation(), Original) > 200.);
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Down();
        AI->Simulate(W, {});
        TestTrue(TEXT("原巢恢复不漂移"), Beast->Encounter() == 3 && Beast->GetActorLocation().Equals(Original, .1) &&
            W.Home == Original && W.Encounter.Generation == 3 && !W.Permit && !W.Navigation.Task && !Beast->Target());
        Down();
        SetWall(Original, 50., ECC_WorldDynamic);
        AI->Simulate(W, {});
        TestTrue(TEXT("固定阻挡重绑邻巢后保留物种"), Beast->Encounter() == 4 && Beast->MonsterId() == Definition && W.Home != Original &&
            Beast->GetActorLocation().Equals(W.Home, .1));
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Down();
        Beast->Generation = MAX_int32;
        AI->Simulate(W, {});
        TestTrue(TEXT("代次耗尽不发布新生命"), !Beast->Health() && Beast->Encounter() == MAX_int32);
        if (!Reset(1)) return true;
        AI->PlacementRound = 0;
        if (!TestTrue(TEXT("独立准备换巢槽位"), Fill().Stats.Selected == 1 && AI->Herd[0].Beast.IsValid())) return true;
        auto& Failed = AI->Herd[0];
        const int32 OldSite = Failed.SiteId;
        const FVector OldHome = Failed.Home;
        Failed.Beast->HitPoints = 0;
        Failed.Beast->SetPhase(EGHWildPhase::Down);
        Failed.Beast->PhaseStart -= Failed.Beast->PhaseDuration + .1;
        SetWall(OldHome, 1500., ECC_WorldDynamic);
        AI->Simulate(Failed, {});
        if (!TestTrue(TEXT("固定障碍封死两圈后只撤销巢号，倒地和代次仍保留"),
            Failed.SiteId == INDEX_NONE && !Failed.Beast.IsValid() && Failed.Rest && !Failed.Rest->Pose &&
            !Failed.Rest->Health && Failed.Rest->Generation == 1 && Failed.RetryAt > World->GetTimeSeconds())) return true;
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Failed.RetryAt = 0.;
        GH::AI::FPlacementBatch Retry;
        AI->PrepareBatch(Retry, World->GetTimeSeconds());
        if (!TestTrue(TEXT("更换天然巢位保留物种和生命"),
            AI->ReserveSite(0, Retry) && Failed.SiteId != OldSite && Failed.MonsterId == Definition &&
            Failed.Rest && !Failed.Rest->Health && Failed.Rest->Generation == 1)) return true;

        if (!Reset(1)) return true;
        AI->PlacementRound = 0;
        const int32 Wolf = Game->Catalogs().Monsters().WildMonsterIds.IndexOfByKey(6101);
        if (!TestTrue(TEXT("选用绑定生命调参的荒原狼"), Wolf != INDEX_NONE)) return true;
        TGuardValue<int32> Species(AI->FirstSpecies, Wolf);
        if (!TestTrue(TEXT("准备跌落槽位"), Fill().Stats.Selected == 1 && AI->Herd[0].Beast.IsValid())) return true;
        auto& Slot = AI->Herd[0];
        Slot.Beast->HitPoints = 7;
        Slot.Beast->HealAfter = World->GetTimeSeconds();
        Slot.Beast->SetActorLocation(Coordinates.CenterCm + FVector::UpVector * AGHWildBeast::BodyHeight);
        Slot.FallSpeed = 500.;
        AI->Simulate(Slot, {});
        if (!TestTrue(TEXT("无支撑的球心终止下落，唤醒保留同一生命"),
            !Slot.FallSpeed && !Slot.Beast.IsValid() && Slot.Rest && !Slot.Rest->Pose &&
            AI->UpdateActivity(0, World->GetTimeSeconds()) && Slot.Beast->Health() == 7 &&
            Slot.Beast->Encounter() == 1 && Slot.Beast->GetActorLocation().Equals(Slot.Home, GH::AI::MaxStepHeight))) return true;
        const FVector First = Slot.Home;
        AI->Sleep(Slot);
        TWeakObjectPtr<AActor> Pending;
        const auto Handle = World->AddOnActorPreSpawnInitialization(FOnActorSpawned::FDelegate::CreateLambda(
            [&](AActor* Actor)
            {
                if (!Actor->IsA<AGHWildBeast>()) return;
                Pending = Actor;
                Home.Close();
            }));
        const bool bActivated = AI->UpdateActivity(0, World->GetTimeSeconds());
        World->RemoveOnActorPreSpawnInitialization(Handle);
        if (!TestTrue(TEXT("延迟创建中关场撤销实体并保留原槽"), !bActivated && !Pending.IsExplicitlyNull() &&
            !Pending.IsValid() && !AI->Scene.IsValid() && AI->Herd.Num() == 1 && AI->Herd[0].Rest &&
            AI->Herd[0].Rest->Health == 7 && !AI->IsCurrent(Scene))) return true;
        FirstHome->Emplace(First);
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(Run));
    // 观察者退出会在下一帧触发空服卸载，等该帧结束再重开。
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.1f));
    const auto Reopen = [this, World, Game, Started, FirstHome]
    {
        if (!*FirstHome) return true;
        auto& Home = Game->Planet();
        if (!Home.Scene() && !TestNotNull(TEXT("重开地表"), Home.Open())) return true;
        auto* Scene = Home.Scene();
        const auto Position = FirstHome->GetValue();
        const FVector Top = Home.Frame().ToWorld(Home.Frame().UpAt(Position) * (Home.Terrain()->OuterRadius() + 1.));
        const bool bReady = Scene && Scene->IsReady() && Scene->EnsureMovement(Position, Top, 900.);
        if (!bReady && Scene && (Scene->IsLoading() || Scene->IsReady()) &&
            FPlatformTime::Seconds() - Started < 150.) return false;
        auto* AI = World->GetSubsystem<UGHWildlife>();
        ON_SCOPE_EXIT
        {
            Home.Close();
            AI->Herd.Reset();
            AI->PlacementRound = 0;
        };
        if (!TestTrue(TEXT("空服重开未重抽名额、巢位或生命"), bReady && AI->Habitat.Get() == &Home && AI->IsCurrent(Scene) &&
            AI->Herd.Num() == 1 && AI->PlacementRound == 1 && AI->Herd[0].Home == Position &&
            AI->Herd[0].Rest && AI->Herd[0].Rest->Health == 7 && !AI->Herd[0].Beast.IsValid())) return true;
        auto* Player = World->SpawnActor<AGHExplorerCharacter>(Position + FVector::ForwardVector * 600., FRotator::ZeroRotator);
        auto* Controller = World->SpawnActor<APlayerController>();
        ON_SCOPE_EXIT
        {
            if (IsValid(Player)) Player->Destroy();
            if (IsValid(Controller)) Controller->Destroy();
        };
        if (!TestTrue(TEXT("重开后创建玩家"), Player && Controller)) return true;
        Controller->Possess(Player);
        auto* Store = World->GetSubsystem<UGHDebugTuning>();
        if (!TestNotNull(TEXT("野怪调参服务"), Store)) return true;
        const auto SetLimit = [Store](int32 Value)
        {
            FGHDebugBatch Batch;
            Batch.Base = Store->Revision(EGHParam::WildHealth);
            Batch.Changes.Emplace(EGHParam::WildHealth, Value);
            return Store->Apply(Batch, false).Ok();
        };
        auto& Slot = AI->Herd[0];
        const int32 OriginalLimit = int32(Store->Get(EGHParam::WildHealth));
        ON_SCOPE_EXIT { TestTrue(TEXT("恢复野怪生命配置"), SetLimit(OriginalLimit)); };
        if (!TestTrue(TEXT("休眠时将下代上限降至现有血量以下"), OriginalLimit > 7 && SetLimit(5))) return true;
        if (!TestTrue(TEXT("重新接近仅唤醒原生命"), Scene->UpdateDemand() && AI->UpdateActivity(0, World->GetTimeSeconds()) &&
            !Slot.Rest && Slot.Beast->Encounter() == 1 && Slot.Beast->Health() == 7 &&
            Slot.Beast->HealthLimit() == OriginalLimit && Slot.Beast->Definition()->Health == 5)) return true;

        auto& Beast = *Slot.Beast.Get();
        AI->Simulate(Slot, {}); // 回巢
        AI->Simulate(Slot, {}); // 游荡回血
        TestEqual(TEXT("按原上限恢复生命"), Beast.Health(), FMath::Min(OriginalLimit, 7 + FMath::Max(1, OriginalLimit / 20)));
        Beast.HitPoints = OriginalLimit - 1;
        Beast.HealAfter = World->GetTimeSeconds();
        AI->Simulate(Slot, {});
        TestTrue(TEXT("回满后停止恢复"), Beast.Health() == OriginalLimit && !Beast.HealAfter);
        Beast.HitPoints = 0;
        Beast.SetPhase(EGHWildPhase::Down);
        Beast.PhaseStart -= Beast.PhaseDuration + .1;
        AI->Simulate(Slot, {});
        TestTrue(TEXT("真正复活才采用新上限"), Slot.Beast.IsValid() && Beast.Encounter() == 2 &&
            Beast.Health() == 5 && Beast.HealthLimit() == 5);
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(Reopen));
    return true;
}
#endif
