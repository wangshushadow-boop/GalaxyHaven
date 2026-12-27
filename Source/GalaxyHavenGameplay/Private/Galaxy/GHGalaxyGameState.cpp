#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"

AGHGalaxyGameState::AGHGalaxyGameState()
{
    WorldCatalogs = CreateDefaultSubobject<UGHWorldCatalogs>(TEXT("WorldCatalogs"));
    HomeState = CreateDefaultSubobject<UGHHomeState>(TEXT("Home"));
    BuildingState = CreateDefaultSubobject<UGHBuildingState>(TEXT("Structures"));
}

void AGHGalaxyGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHGalaxyGameState, GameplayRules);
    DOREPLIFETIME(AGHGalaxyGameState, Chart);
}

void AGHGalaxyGameState::PublishChart()
{
    if (!HasAuthority() || !Chart.Planets.IsEmpty()) return;
    WorldCatalogs->Publish();
    Chart.Generate(*GetWorld());
    if (Chart.bFailed) return;
    if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>())
    {
        ConfigureRules(*Store);
        GameplayRules = Store->Snapshot(0);
        Store->Changed.AddUObject(this, &ThisClass::OnTuned, Store);
    }
    Home().Initialize(Chart);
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
    Store.SetBaseline(P::NewSeed, Chart.TerrainSeed);
    Store.SetBaseline(P::NewDiameter, Chart.Home.DiameterM);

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
        Home().Fail(NSLOCTEXT("GHPlanet", "RulesMismatch", "玩法参数版本不兼容，请更新客户端。"));
        UE_LOG(LogTemp, Error, TEXT("%s"), *Home().Error().ToString());
        return;
    }
    if (Home().Terrain()) return;
    Structures().AwaitSnapshot();
    Home().Initialize(Chart);
}
