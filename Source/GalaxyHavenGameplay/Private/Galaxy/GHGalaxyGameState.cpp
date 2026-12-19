#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHHomeScene.h"

void AGHGalaxyGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHGalaxyGameState, Chart);
}

void AGHGalaxyGameState::PublishChart()
{
    // 版本和编号以当前世界的 GameState 为会话边界。重开家园不能重发星图或清空历史。
    if (!HasAuthority() || HomeTerrain.IsValid())
    {
        return;
    }

    const auto* Galaxy = GetWorld()->GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    CloseHome();
    HomePieces.Reset();
    BlockDamage.Reset();
    Buildings.Reset();
    for (auto& Delta : BuildHistory) Delta.Reset();
    BuildRevision = TerrainRevision = 0;
    Chart = {};
    Chart.Placement = BuildSettings;
    Chart.Placement.Normalize();
    if (FMath::IsFinite(BlastRadiusCm) && BlastRadiusCm > 0) Chart.BlastRadius = BlastRadiusCm;
    HomeError = FText::GetEmpty();
    LocalHome.Reset();
    HomeTerrain.Reset();
    if (!Map)
    {
        Chart.bFailed = true;
        return;
    }

    Chart.Seed = Map->Seed;
    const auto ToString = [](std::string_view Value)
    {
        if (Value.empty()) return FString();
        const FUTF8ToTCHAR Converted(Value.data(), static_cast<int32>(Value.size()));
        return FString(Converted.Length(), Converted.Get());
    };
    TMap<FString, int32> Indices;
    for (const auto& Source : Map->Planets)
    {
        if (Source.Kind == GH::Galaxy::EKind::Home)
        {
            continue;
        }
        FGHChartPlanet& Planet = Chart.Planets.AddDefaulted_GetRef();
        Planet.Id = UTF8_TO_TCHAR(Source.Id.c_str());
        Planet.Name = ToString(Source.Name);
        Planet.Arm = ToString(Source.Arm);
        Planet.Resources = ToString(Source.Resources);
        Planet.DiameterM = Source.DiameterM;
        Planet.Position = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        Indices.Add(Planet.Id, Chart.Planets.Num() - 1);
    }
    for (const auto& Link : Map->Routes)
    {
        if (Link.Access == GH::Galaxy::EAccess::Authorized)
        {
            continue;
        }
        auto& Destination = Chart.Planets[Indices.FindChecked(UTF8_TO_TCHAR(Link.To.c_str()))];
        Destination.Previous = Indices.FindChecked(UTF8_TO_TCHAR(Link.From.c_str()));
        Destination.bFree = Link.Access == GH::Galaxy::EAccess::Free;
    }
    auto LocalMap = *Map;
    if (!GH::Galaxy::TryAddHome(LocalMap, 1))
    {
        Chart.bFailed = true;
        return;
    }
    const auto& Home = LocalMap.Planets.back();
    Chart.Home.Id = UTF8_TO_TCHAR(Home.Id.c_str());
    Chart.Home.Name = TEXT("共享星球");
    Chart.Home.Position = FVector2f(Home.X, Home.Y) / float(GH::Galaxy::DiskRadius);
    Chart.Home.DiameterM = 200;
    Chart.Home.Previous = Indices.FindChecked(TEXT("C"));
    Chart.TerrainSeed = Home.TerrainSeed;
    Chart.GeneratorVersion = GH::Planet::FHomeTerrain::GeneratorVersion;
    OnRep_Chart();
    ForceNetUpdate();
}

void AGHGalaxyGameState::OnRep_Chart()
{
    if (Chart.bFailed || Chart.Planets.IsEmpty()) return;
    if (Chart.GeneratorVersion != GH::Planet::FHomeTerrain::GeneratorVersion ||
        Chart.Home.DiameterM <= 0 || Chart.Home.Id.IsEmpty())
    {
        HomeError = NSLOCTEXT("GHPlanet", "Version", "星球生成参数不兼容，请更新客户端。");
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
    {
        const auto& T = Chart.Placement;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven placement tuning lift=%d max=%d depth=%.2f,%.2f slope=%.3f skin=%.2f inset=%.2f snap=%.2f,%.2f"),
            T.LiftStepCm, T.MaxLiftSteps, T.FreeDepthCm, T.SnapDepthCm, T.MinGroundDot, T.ContactSkinCm,
            T.DecorInsetCm, T.SnapEnterCm, T.SnapExitCm);
    }
#endif
    LocalHome = Chart.Home;
    LocalHome->HomeSeed = Chart.TerrainSeed;
    HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(Chart.TerrainSeed, Chart.Home.DiameterM);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet id=%s version=%d seed=%u diameter=%d"),
        *Chart.Home.Id, Chart.GeneratorVersion, Chart.TerrainSeed, Chart.Home.DiameterM);
    if (GetNetMode() == NM_Client)
    {
        BuildRevision = INDEX_NONE;
        OpenHome();
    }
}

AGHHomeScene* AGHGalaxyGameState::GetHomeScene() const
{
    return HomeScene.Get();
}

AGHHomeScene* AGHGalaxyGameState::OpenHome()
{
    if (!HomeTerrain) return nullptr;
    if (HomeScene.IsValid()) return HomeScene.Get();
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    HomeScene = GetWorld()->SpawnActor<AGHHomeScene>(Spawn);
    if (HomeScene.IsValid()) HomeScene->Start(*this);
    return HomeScene.Get();
}

void AGHGalaxyGameState::CloseHome()
{
    if (!HasAuthority() || !HomeScene.IsValid()) return;
    // 场景只在空服时卸载。已有玩家或仍在分页的连接继续使用当前碰撞和同步游标。
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (auto* Player = It->Get(); Player && Player->GetNetConnection()) return;
    if (HomeScene->IsReady())
    {
        for (auto& Part : HomePieces)
        {
            if (Part.bRemoved || !Part.GroupId || Part.Id != Part.GroupId) continue;
            auto* Group = HomeScene->FindDebris(Part.GroupId);
            if (!Group || !Group->IsActiveGroup()) continue;
            auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
            Part.Motion = MakeShared<GH::Building::FMotion>();
            Part.Motion->Pose = Group->GetActorTransform();
            Part.Motion->Velocity = Body->GetPhysicsLinearVelocity();
            Part.Motion->Spin = Body->GetPhysicsAngularVelocityInRadians();
            Part.Motion->bSleeping = !Body->IsAnyRigidBodyAwake();
        }
    }
    HomeScene->Destroy();
    HomeScene.Reset();
}
