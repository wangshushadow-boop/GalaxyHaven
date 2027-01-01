#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Home/GHHomeWorld.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCatalog.h"
#include <gametools/math/space.hpp>

AGHGalaxyGameState::AGHGalaxyGameState()
{
    WorldCatalogs = CreateDefaultSubobject<UGHWorldCatalogs>(TEXT("WorldCatalogs"));
    LocalPlanet = CreateDefaultSubobject<UGHPlanetInstance>(TEXT("Planet"));
    LocalPlanet->BuildingState = CreateDefaultSubobject<UGHBuildingState>(TEXT("Structures"));
}

FVector AGHGalaxyGameState::FBlastCue::Position(FVector V, FVector A, double Age, double Drag) const
{
    const auto Offset = gametools::math::displacement({V.X,V.Y,V.Z},{A.X,A.Y,A.Z},Age,Drag);
    return Offset ? Center + FVector(Offset->x,Offset->y,Offset->z) : Center;
}

void AGHGalaxyGameState::MulticastBlast_Implementation(FVector_NetQuantize10 Center, float Radius, float Wood)
{
    if (GetNetMode() == NM_DedicatedServer) return;
    if (Blasts.Num() >= 8) Blasts.RemoveAt(0,1,EAllowShrinking::No);
    Blasts.Add(FBlastCue{Center,GetWorld()->GetTimeSeconds(),Radius,Wood});
}

void AGHGalaxyGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHGalaxyGameState, GameplayRules);
    DOREPLIFETIME(AGHGalaxyGameState, Chart);
}

void GH::Coop::PublishFrontier(FGHGalaxyHost& Host, const FGHFrontier* Zone)
{
    Host.bFrontierPublished = Zone != nullptr;
    for (const auto& Pair : Host.Worlds)
    {
        const auto* World = Pair.Value.Get();
        auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (Game && Game->HasAuthority() && Game->Chart.UpdateFrontier(Zone))
            Game->ForceNetUpdate();
    }
}

void AGHGalaxyGameState::PublishChart()
{
    if (GetNetMode() != NM_DedicatedServer || !Chart.Planets.IsEmpty()) return;
    FGHGalaxyChart Next;
    TArray<uint8> WorldData;
    auto Field = Next.Generate(*GetWorld(), WorldData);
    if (!Field)
    {
        Chart.bFailed = true;
        return;
    }
    Chart = MoveTemp(Next);
    if (auto* Host = FGHGalaxyHost::For(*GetWorld()); Host && Host->bFrontierPublished)
    {
        const auto& State = Host->Coop.FindChecked(EGHCoopTopic::Frontier);
        const int64 Now = State.ServerTime();
        if (Now > 0 && (!State.Frontier.Until || Now < State.Frontier.Until))
            Chart.UpdateFrontier(&State.Frontier);
        else GH::Coop::PublishFrontier(*Host, nullptr);
    }
    WorldCatalogs->Publish(Chart.Generation.PlanetId);
    if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>())
    {
        ConfigureRules(*Store);
        GameplayRules = Store->Snapshot(0);
        Store->Changed.AddUObject(this, &ThisClass::OnTuned, Store);
    }
    Planet().Initialize(Chart, MoveTemp(Field));
    if (!WorldData.IsEmpty() && !GH::Home::RestoreWorld(*GetWorld(), WorldData))
    {
        Planet().Fail(INVTEXT("家园存档与地形不一致，已停止登陆。"));
        Chart.bFailed = true;
    }
    if (!Planet().Terrain() || Chart.bFailed)
    {
        Chart = {};
        Chart.bFailed = true;
    }
    ForceNetUpdate();
}

void AGHGalaxyGameState::ConfigureRules(UGHDebugTuning& Store)
{
    using P = EGHParam;
    auto Placement = BuildSettings;
    Placement.FreeDepthCm = Store.Configured(P::FreeDepth, Placement.FreeDepthCm);
    Placement.SnapDepthCm = Store.Configured(P::SnapDepth, Placement.SnapDepthCm);
    Placement.ContactSkinCm = Store.Configured(P::Skin, Placement.ContactSkinCm);
    Placement.SnapEnterCm = Store.Configured(P::SnapEnter, Placement.SnapEnterCm);
    Placement.SnapExitCm = Store.Configured(P::SnapExit, Placement.SnapExitCm);
    Placement.Normalize();
    Store.SetBaseline(P::FreeDepth, Placement.FreeDepthCm);
    Store.SetBaseline(P::SnapDepth, Placement.SnapDepthCm);
    Store.SetBaseline(P::Skin, Placement.ContactSkinCm);
    Store.SetBaseline(P::SnapEnter, Placement.SnapEnterCm);
    Store.SetBaseline(P::SnapExit, Placement.SnapExitCm);
    // 下局预设只适用于独立家园。
    if (Chart.Generation.PlanetId == TEXT("H1"))
    {
        Store.SetBaseline(P::NewSeed, Chart.Generation.TerrainSeed);
        Store.SetBaseline(P::NewDiameter, Chart.Generation.DiameterM);
    }

    const auto Configure = [&Store](EGHParam Id, auto Value)
    {
        Store.SetBaseline(Id, Store.Configured(Id, Value));
    };
    Configure(P::BlastRadius, FMath::IsFinite(BlastRadiusCm) && BlastRadiusCm > 0 ? BlastRadiusCm : GH::Defaults::BlastRadius);
    Configure(P::BlastSpeed, BlastSpeed);
    Configure(P::ImpactSpeed, ImpactSpeed);
    Configure(P::WinchSpeed, WinchSpeed);
    Configure(P::WinchMaxForce, WinchMaxForce);
    Configure(P::RockImpactSpeed, RockImpactSpeed);
    Configure(P::FoundationImpactSpeed, FoundationImpactSpeed);
    Configure(P::MaxImpulseSpeed, MaxImpulseSpeed);
    Configure(P::ImpactTargetsPerStep, ImpactTargetsPerStep);
}

void AGHGalaxyGameState::OnTuned(EGHParam Id, UGHDebugTuning* Store)
{
    // 整批调参已提交，按领域版本只发布一次。
    if (GH::Debug::Def(Id).Local() || GameplayRules.Revisions[uint16(Id)] == Store->Revision(Id)) return;
    GameplayRules = Store->Snapshot(0);
    ForceNetUpdate();
}

void AGHGalaxyGameState::OnRep_World()
{
    // 星图和规则可以先后到达。热更新只接收新规则，不重新生成世界。
    if (Chart.bFailed || Chart.Planets.IsEmpty() || GameplayRules.Values.IsEmpty()) return;
    auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>();
    if (!Store || !Store->Receive(GameplayRules))
    {
        Planet().Fail(NSLOCTEXT("GHPlanet", "RulesMismatch", "玩法参数版本不兼容，请更新客户端。"));
        UE_LOG(LogTemp, Error, TEXT("%s"), *Planet().Error().ToString());
        return;
    }
    if (Planet().Terrain())
    {
        OnChartChanged.Broadcast(Chart);
        return;
    }
    Planet().Structures().AwaitSnapshot();
    Planet().Initialize(Chart, nullptr);
}
