#include "Planet/GHHomeScene.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMemory.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCatalog.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlazaTest, "GalaxyHaven.Server.Plaza",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPlazaTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!TestTrue(TEXT("空服主星和正式目录"), Game && !World->GetNumPlayerControllers() &&
        Game->Planet().Terrain() && !Game->Planet().Scene() && Game->Planet().Role() == EGHPlanetRole::Hub &&
        Game->GetChart().Homes.IsEmpty() && !GetDefault<UGHPlanetCatalog>()->Find(TEXT("H1")))) return false;

    // 只在本次同步断言内追加同类星位，复用正式星图描述和准入规则。
    {
        auto* Catalog = GetMutableDefault<UGHPlanetCatalog>();
        const auto* Hill = Catalog->Find(TEXT("B1"));
        if (!TestNotNull(TEXT("铜丘定义"), Hill)) return false;
        auto Expanded = Catalog->Planets;
        Expanded.Add(*Hill);
        Expanded.Last().Id = TEXT("B2");
        TGuardValue<TArray<FGHPlanetDefinition>> Override(Catalog->Planets, MoveTemp(Expanded));
        auto Chart = Game->GetChart();
        Chart.DescribeSites(Game->Catalogs());
        const auto* Added = Catalog->Find(TEXT("B2"));
        const auto* Node = Chart.Planets.FindByPredicate([](const auto& P){ return P.Id == TEXT("B2"); });
        TestTrue(TEXT("新增星位显示同一矿带、复用地形模板和往返权限"), Node && Added &&
            Node->DiameterM == Added->DiameterFor(Chart.Seed) &&
            Node->Resources.Contains(TEXT("富铜")) && Node->Resources.Contains(TEXT("预览")) &&
            GH::Planet::DescribePlanet(Node->Id, Node->DiameterM, Chart.Seed, 0, TEXT("CopperHill")).IsSet() &&
            Catalog->CanFly(TEXT("C"), Node->Id) && Catalog->CanFly(Node->Id, TEXT("C")) &&
            !Catalog->CanFly(Node->Id, TEXT("B1")));
    }

    // 两个独立控制器分别订阅广场和背面窗口。释放远端后再重开，复查站点、路面与块集合。
    struct FVisit
    {
        double Started = FPlatformTime::Seconds();
        TWeakObjectPtr<APlayerController> Local, Remote;
        TWeakObjectPtr<AGHFieldStation> Service, Port;
        TSet<FIntVector> Baseline;
        uint32 CRC = 0;
        int32 Round = 0;
        bool bAway = false;
    };
    const auto Run = MakeShared<FVisit>();
    Run->Local = World->SpawnActor<APlayerController>();
    Run->Remote = World->SpawnActor<APlayerController>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Game, Run]
    {
        auto& Planet = Game->Planet();
        auto& VisitWorld = *Game->GetWorld();
        const auto Finish = [&]
        {
            if (Run->Local.IsValid()) Run->Local->Destroy();
            if (Run->Remote.IsValid()) Run->Remote->Destroy();
            Planet.Close();
            return true;
        };
        auto* Scene = Planet.Open();
        if (!Scene || !Planet.Error().IsEmpty() || !Run->Local.IsValid() || !Run->Remote.IsValid() ||
            FPlatformTime::Seconds() - Run->Started > 150.)
        {
            AddError(TEXT("主星窗口加载、回收或重开失败"));
            return Finish();
        }
        if (!Scene->IsReady()) return false;
        const auto& Sites = Planet.Terrain()->Landmarks();
        const auto Center = Planet.Frame().ToWorld(Sites.Plateau).GridSnap(1.);
        const auto Far = Planet.Frame().ToWorld(-Sites.Plateau);
        const auto Keys = Scene->InstalledTerrainKeys();
        const auto Record = [&](const TCHAR* Phase)
        {
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf plaza phase=%s round=%d chunks=%d process_mib=%.2f"),
                Phase, Run->Round, Keys.Num(), FPlatformMemory::GetStats().UsedPhysical / (1024. * 1024.));
        };
        if (Run->bAway)
        {
            uint32 Digest = 0;
            if (!Scene->LandingDigest(*Run->Remote.Get(), Run->Round + 1, true, Digest) ||
                !Scene->LandingDigest(*Run->Local.Get(), 1, true, Digest)) return false;
            TestTrue(TEXT("异地订阅保留广场"), Keys.Num() > Run->Baseline.Num() && Keys.Includes(Run->Baseline));
            Record(TEXT("away"));
            Scene->ReleaseLandingRegion(*Run->Remote.Get());
            Run->bAway = false;
            ++Run->Round;
            return false;
        }
        if (Run->Round && (Keys.Num() != Run->Baseline.Num() || !Keys.Includes(Run->Baseline))) return false;
        auto* Service = AGHFieldStation::StationAt(VisitWorld, EGHStationSite::Service);
        auto* Port = AGHFieldStation::StationAt(VisitWorld, EGHStationSite::Port);
        int32 Stations = 0;
        for (TActorIterator<AGHFieldStation> It(&VisitWorld); It; ++It) ++Stations;
        if (!TestTrue(TEXT("广场始终只有两个公共站点"), Stations == 2 && AGHFieldStation::Ready(VisitWorld))) return Finish();
        for (FVector Landing : Sites.Landing)
        {
            const FVector Road[] = {Landing, Sites.Plateau, FMath::Lerp(Sites.Plateau, Sites.Port, .5)};
            TestFalse(TEXT("落点至登船区的地面和胶囊净空连续"), GH::Planet::SampleWalkablePath(VisitWorld, Road).IsEmpty());
        }
        if (!Run->Round)
        {
            Run->Baseline = Keys;
            Run->CRC = Scene->PlateauCRC();
            Run->Service = Service;
            Run->Port = Port;
        }
        else TestTrue(TEXT("站点不重建、台地几何不漂移"), Run->CRC == Scene->PlateauCRC() &&
            Run->Service.Get() == Service && Run->Port.Get() == Port);
        Record(TEXT("plaza"));
        if (Run->Round == 3 || HasAnyErrors()) return Finish();
        if (Run->Round == 2)
        {
            Planet.Close();
            ++Run->Round;
            return false;
        }
        Run->bAway = Scene->SetLandingRegion(*Run->Local.Get(), 1, Center) &&
            Scene->SetLandingRegion(*Run->Remote.Get(), Run->Round + 1, Far);
        if (!TestTrue(TEXT("独立双窗口订阅"), Run->bAway)) return Finish();
        return false;
    }));
    return true;
}
#endif
