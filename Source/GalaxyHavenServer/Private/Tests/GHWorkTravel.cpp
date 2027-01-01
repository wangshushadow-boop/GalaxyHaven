#include "Tests/GHWorkTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWorkApproach.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "SmartObjectComponent.h"
#include "Tests/AutomationCommon.h"

namespace GH::WorkTests
{
    struct FTrip
    {
        TWeakObjectPtr<AGHPlanetCharacter> Worker;
        FVector Origin;
        double Distance = 0., Farthest = 0., Seconds = 0.;
        int32 Probes = 0, Replans = 0;

        bool Returned() const { return Farthest > 200. && Distance < 45.; }
    };

    struct FTravelCase
    {
        enum class EStage { Setup, Handoff, Block, Race, Retry };
        EStage Stage = EStage::Setup;
        double Start = FPlatformTime::Seconds(), DispatchSeconds = 0., RetryAt = 0.;
        TArray<TSharedRef<FTrip>> Trips;
        TWeakObjectPtr<UBoxComponent> Wall;
        int32 Revision[2]{}, Wood[2]{};
        int32 Loser = INDEX_NONE;

        ~FTravelCase()
        {
            if (Wall.IsValid()) Wall->DestroyComponent();
            for (const auto& Trip : Trips)
                if (Trip->Worker.IsValid()) Trip->Worker->Destroy();
        }

        bool Dispatch(const FParticipant& Player, float Speed = 0.f)
        {
            auto* Journey = Player.Session->GetOwner()->FindComponentByClass<UGHJourney>();
            if (!Journey || Journey->HasPendingWork()) return false;
            // 客户端只负责打开营地，专服在同一帧通过原请求通道发送两笔开工，避免网络到达顺序影响竞争。
            const auto Request = Player.Request(EGHAction::StartRecipe, 100 + Trips.Num());
            const double Before = FPlatformTime::Seconds();
            Journey->ServerAct(Request);
            DispatchSeconds += FPlatformTime::Seconds() - Before;
            if (!Journey->HasPendingWork(Request.Id)) return false;

            // 只旁观真实的派工组件。移动、回执、占位和销毁均由正式入口处理。
            for (auto* Worker : TActorRange<AGHPlanetCharacter>(Player.Pawn->GetWorld()))
            {
                auto* Walk = Worker->FindComponentByClass<UGHWorkApproach>();
                if (!Walk || Walk->ObserveStep) continue;
                const auto Trip = MakeShared<FTrip>();
                Trips.Add(Trip);
                Trip->Worker = Worker;
                Trip->Origin = Worker->GetActorLocation();
                if (Speed > 0.f) Worker->GetCharacterMovement()->MaxWalkSpeed = Speed;
                Walk->ObserveStep = [Trip](const AI::FWorkRoute& Path, FVector Position, double Seconds)
                {
                    Trip->Seconds += Seconds;
                    Trip->Probes = Path.Probes;
                    Trip->Replans = Path.Replans;
                    Trip->Distance = FVector::Dist(Position, Trip->Origin);
                    Trip->Farthest = FMath::Max(Trip->Farthest, Trip->Distance);
                };
                return Worker->GetActorEnableCollision() && !Worker->GetController() && Walk->OnFinished.IsBound();
            }
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkTravelTest, "GalaxyHaven.Server.WorkTravel",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWorkTravelTest::RunTest(const FString&)
{
    using namespace GH::WorkTests;
    using EStage = FTravelCase::EStage;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestTrue(TEXT("双人家园派工场景"), World && FParse::Param(FCommandLine::Get(), TEXT("GHWorkTravel"))))
        return false;
    const auto Run = MakeShared<FTravelCase>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run, World]
    {
        if (!IsValid(World) || FPlatformTime::Seconds() - Run->Start > 110.)
        {
            AddError(TEXT("等待双人派工、中断、重试和返程超时"));
            return true;
        }
        const auto Players = AtCamp(*World);
        if (Players.Num() != 2) return false;
        auto& Camp = *Players[0].Session->State().Camp.Get();
        if (!TestTrue(TEXT("两名雇主共享同一工位"), Players[1].Session->State().Camp == &Camp)) return true;
        if (Run->Stage == EStage::Setup)
        {
            for (int32 I = 0; I < 2; ++I)
            {
                const auto& Player = Players[I];
                FGHSessionSnapshot Saved;
                FGHPlayerInventory Stock;
                if (!TestTrue(TEXT("提取雇主的独立快照"), Player.Session->ReleasePlayer(Saved))) return true;
                Player.Bag->ReleasePlayer(Stock);
                Hire(Saved, Stock);
                Player.Restore(MoveTemp(Saved), MoveTemp(Stock));
                Run->Revision[I] = Player.Bag->GetSnapshot().Revision;
                Run->Wood[I] = Player.Bag->GetSnapshot().Quantity(GH::Inventory::Wood);
            }
            Run->Stage = EStage::Handoff;
            return !TestTrue(TEXT("雇主首次派工"), Run->Dispatch(Players[0], 200.f));
        }

        const auto& Last = *Run->Trips.Last();
        const bool bRace = Run->Stage == EStage::Race;
        if (Run->Stage == EStage::Handoff || Run->Stage == EStage::Block)
        {
            if (Last.Worker.IsValid())
            {
                if (!TestTrue(TEXT("途中没有预占或提前扣料"), !Camp.FindComponentByClass<USmartObjectComponent>() &&
                    !Camp.IsOperating() && Players[0].Bag->GetSnapshot().Revision == Run->Revision[0])) return true;
                if (Last.Distance < 35. || Run->Wall.IsValid()) return false;
                if (Run->Stage == EStage::Handoff)
                {
                    auto* PC = Players[0].Pawn->GetController();
                    PC->UnPossess();
                    PC->Possess(Players[0].Pawn);
                }
                else
                {
                    auto* Wall = NewObject<UBoxComponent>(&Camp);
                    Run->Wall = Wall;
                    Wall->SetGenerateOverlapEvents(false);
                    Wall->SetBoxExtent(FVector(80., 80., 250.));
                    Wall->SetWorldLocationAndRotation(FGHWorkSlots::WorkPoint(Camp), Camp.GetActorQuat());
                    Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                    Wall->SetCollisionResponseToAllChannels(ECR_Block);
                    Wall->RegisterComponent();
                }
                return false;
            }
        }
        else if (Last.Worker.IsValid() || (bRace && Run->Trips[2]->Worker.IsValid())) return false;

        int32 Started = 0;
        for (int32 I = 0; I < 2; ++I)
        {
            const auto& Order = Players[I].Session->State().Production.Places[0].Order;
            const auto& Bag = Players[I].Bag->GetSnapshot();
            const auto* Journey = Players[I].Session->GetOwner()->FindComponentByClass<UGHJourney>();
            if (!TestTrue(TEXT("派工结束后自动解除等待，同一雇主最多扣料一次"), Journey && !Journey->HasPendingWork() &&
                (Order.Id == 0 || Order.Id == 1) && Bag.Revision == Run->Revision[I] + Order.Id &&
                Bag.Quantity(GH::Inventory::Wood) == Run->Wood[I] - 2 * Order.Id)) return true;
            Started += Order.Id;
            if (bRace)
            {
                const auto& Trip = *Run->Trips[2 + I];
                if (!TestTrue(TEXT("两名工人均进入行程，仅胜者回到出发处"),
                    Trip.Farthest > 35. && Trip.Returned() == (Order.Id == 1))) return true;
                if (!Order.Id) Run->Loser = I;
            }
        }
        if (Run->Stage == EStage::Handoff)
        {
            if (!TestTrue(TEXT("途中换控自动撤单且可以重试"), Last.Farthest >= 35. && !Started &&
                !Camp.IsOperating() && Run->Dispatch(Players[0], 200.f))) return true;
            Run->Stage = EStage::Block;
            return false;
        }
        if (Run->Stage == EStage::Block)
        {
            if (!TestTrue(TEXT("封路后仅重查一次，自动取消且没有工位残留"), Run->Wall.IsValid() && !Started &&
                !Camp.IsOperating() && Last.Replans == 1 && Last.Probes >= 4 && !Camp.FindComponentByClass<USmartObjectComponent>()))
                return true;
            Run->Wall->DestroyComponent();
            Run->Stage = EStage::Race;
            return !TestTrue(TEXT("清障后两名雇主同帧派工"), Run->Dispatch(Players[0]) && Run->Dispatch(Players[1]));
        }
        if (bRace)
        {
            if (!TestTrue(TEXT("同一工位仅一名工人开工"), Started == 1)) return true;
            Run->RetryAt = World->GetTimeSeconds();
            Run->Stage = EStage::Retry;
            return !TestTrue(TEXT("未开工的一方可重新派工"), Run->Dispatch(Players[Run->Loser], 50.f));
        }
        if (!TestTrue(TEXT("低速工人也能完成去程和返程"),
            Started == 2 && Last.Returned() && World->GetTimeSeconds() - Run->RetryAt > 8.)) return true;
        for (const auto& Player : Players)
            if (Player.Session->State().Production.Places[0].Order.Stage != EGHOrder::Ready) return false;

        double Seconds = 0.;
        int32 Probes = 0, Replans = 0, Returned = 0;
        for (const auto& Trip : Run->Trips)
        {
            Probes += Trip->Probes;
            Replans += Trip->Replans;
            Seconds += Trip->Seconds;
            Returned += Trip->Returned();
        }
        UE_LOG(LogTemp, Display, TEXT("ServerWorkTravel OK workers=2 trips=%d cancelled=%d returned=%d probes=%d replans=%d dispatch_us=%.3f travel_us=%.3f"),
            Run->Trips.Num(), Run->Trips.Num() - Returned, Returned, Probes, Replans, Run->DispatchSeconds * 1.e6, Seconds * 1.e6);
        return true;
    }));
    return true;
}
#endif
