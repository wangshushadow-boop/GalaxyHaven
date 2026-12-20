#include "Galaxy/GHInventoryGameMode.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildingSync.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHTerrainSync.h"

AGHInventoryGameMode::AGHInventoryGameMode()
{
    PlayerControllerClass = AGHInventoryPlayerController::StaticClass();
    GameStateClass = AGHGalaxyGameState::StaticClass();
}

void AGHInventoryGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
    // 等待两端的地表碰撞就绪，避免先生成一个悬空的默认角色。
    if (GetNetMode() == NM_DedicatedServer)
    {
        if (auto* State = GetGameState<AGHGalaxyGameState>()) State->OpenHome();
        return;
    }
    Super::HandleStartingNewPlayer_Implementation(NewPlayer);
}

AGHInventoryPlayerController::AGHInventoryPlayerController()
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    CreateDefaultSubobject<UGHDebugComponent>(TEXT("DebugTools"));
#endif
    TerrainSync = CreateDefaultSubobject<UGHTerrainSync>(TEXT("TerrainSync"));
    BuildingSync = CreateDefaultSubobject<UGHBuildingSync>(TEXT("BuildingSync"));
    CreateDefaultSubobject<UGHBlueprintComponent>(TEXT("Blueprints"));
    CreateDefaultSubobject<UGHInventoryComponent>(TEXT("Inventory"));
    CreateDefaultSubobject<UGHJourney>(TEXT("Journey"));
}

void AGHInventoryPlayerController::ReceivedPlayer()
{
    Super::ReceivedPlayer();
    if (!IsLocalController() || GetNetMode() != NM_Client) return;
    if (auto* State = GetWorld()->GetGameState()) WaitForSurface(State);
    else GetWorld()->GameStateSetEvent.AddUObject(this, &ThisClass::WaitForSurface);
}

void AGHInventoryPlayerController::WaitForSurface(AGameStateBase* GameState)
{
    // 控制器、星图和地表碰撞可以按任意顺序就绪。
    auto* State = Cast<AGHGalaxyGameState>(GameState);
    if (!State) return;
    ConfirmSurface();
    if (!bConfirmed) State->OnHomeGenerationFinished.AddUObject(this, &ThisClass::ConfirmSurface);
}

void AGHInventoryPlayerController::ConfirmSurface()
{
    if (bConfirmed) return;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || !Scene->IsReady()) return;
    State->OnHomeGenerationFinished.RemoveAll(this);
    bConfirmed = true;
    const auto& Chart = State->GetChart();
    ServerSurfaceReady(Chart.GeneratorVersion, Chart.TerrainSeed, Scene->GetSurfaceCRC());
}

void AGHInventoryPlayerController::ServerSurfaceReady_Implementation(int32 Version, uint32 Seed, uint32 CRC)
{
    if (bRequestedLanding || GetPawn()) return;
    bRequestedLanding = true;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || Version != State->GetChart().GeneratorVersion || Seed != State->GetChart().TerrainSeed)
    {
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "WrongPlanet", "星球参数不匹配，请重新连接。"));
        return;
    }
    if (Scene->IsLoading()) State->OnHomeGenerationFinished.AddUObject(this, &ThisClass::FinishLanding, CRC);
    else FinishLanding(CRC);
}

void AGHInventoryPlayerController::FinishLanding(uint32 CRC)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (State) State->OnHomeGenerationFinished.RemoveAll(this);
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    const bool bReady = Scene && Scene->IsReady();
    const uint32 ServerCRC = Scene ? Scene->GetSurfaceCRC() : 0;
    if (!bReady || ServerCRC != CRC)
    {
        UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven terrain mismatch: client=%08x server=%08x"), CRC, ServerCRC);
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "Mismatch", "地表生成结果不一致，请检查游戏版本。"));
        return;
    }
    TerrainSync->BeginSync(FSimpleDelegate::CreateUObject(this, &ThisClass::BeginBuildingSync));
}

void AGHInventoryPlayerController::BeginBuildingSync()
{
    // 建筑同步收到客户端对地形和建筑当前版本的共同确认后，才会触发落地。
    BuildingSync->BeginSync(FSimpleDelegate::CreateUObject(this, &ThisClass::LandOnSurface));
}

void AGHInventoryPlayerController::LandOnSurface()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || !Scene->Land(*this))
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "Landing", "服务端未找到安全落点。"));
}

void AGHInventoryPlayerController::ClientLandingFailed_Implementation(const FText& Reason)
{
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->HomeError = Reason;
}
