#include "Galaxy/GHInventoryGameMode.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildingSync.h"
#include "Debug/GHDebug.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHTerrainSync.h"
#include "TimerManager.h"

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
        if (auto* State = GetGameState<AGHGalaxyGameState>()) State->Home().Open();
        return;
    }
    Super::HandleStartingNewPlayer_Implementation(NewPlayer);
}

bool AGHInventoryGameMode::PlayerCanRestart_Implementation(APlayerController* Player)
{
    // 等待同步期间也会收到引擎的重生请求。专服只在现场确认后通过 Land 分配角色。
    return GetNetMode() != NM_DedicatedServer && Super::PlayerCanRestart_Implementation(Player);
}

void AGHInventoryGameMode::Logout(AController* Exiting)
{
    Super::Logout(Exiting);
    if (GetNetMode() != NM_DedicatedServer) return;
    // Logout 内离开的控制器可能仍在世界列表里。下一帧再看现场，期间新连接也会阻止卸载。
    if (auto* State = GetGameState<AGHGalaxyGameState>())
        GetWorldTimerManager().SetTimerForNextTick(&State->Home(), &UGHHomeState::Close);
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
    if (GetNetMode() == NM_DedicatedServer)
    {
        if (const auto* Connection = GetNetConnection())
        {
            JoinStart = FPlatformTime::Seconds();
            JoinOutBytes = uint32(Connection->OutTotalBytes);
            JoinInBytes = uint32(Connection->InTotalBytes);
        }
        return;
    }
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
    if (!bConfirmed) State->Home().OnGenerated.AddUObject(this, &ThisClass::ConfirmSurface);
}

void AGHInventoryPlayerController::ConfirmSurface()
{
    if (bConfirmed) return;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Home().Scene() : nullptr;
    const auto Terrain = State ? State->Home().Terrain() : nullptr;
    if (!Scene || !Scene->IsReady() || !Terrain) return;
    State->Home().OnGenerated.RemoveAll(this);
    bConfirmed = true;
    ServerSurfaceReady(State->GetChart().Generation, Scene->GetSurfaceCRC(), Terrain->MaterialCRC(),
        Terrain->LandmarkCRC(), Terrain->EnvironmentCRC());
}

void AGHInventoryPlayerController::ServerSurfaceReady_Implementation(const FGHPlanetGeneration& Generation,
    uint32 GeometryCRC, uint32 MaterialCRC, uint32 LandmarkCRC, uint32 EnvironmentCRC)
{
    if (bRequestedLanding || GetPawn()) return;
    bRequestedLanding = true;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Home().Scene() : nullptr;
    if (!Scene || !(Generation == State->GetChart().Generation))
    {
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "WrongPlanet", "星球参数不匹配，请重新连接。"));
        return;
    }
    if (Scene->IsLoading())
        State->Home().OnGenerated.AddUObject(this, &ThisClass::FinishLanding, GeometryCRC, MaterialCRC, LandmarkCRC, EnvironmentCRC);
    else FinishLanding(GeometryCRC, MaterialCRC, LandmarkCRC, EnvironmentCRC);
}

void AGHInventoryPlayerController::FinishLanding(uint32 GeometryCRC, uint32 MaterialCRC, uint32 LandmarkCRC, uint32 EnvironmentCRC)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (State) State->Home().OnGenerated.RemoveAll(this);
    auto* Scene = State ? State->Home().Scene() : nullptr;
    const auto Terrain = State ? State->Home().Terrain() : nullptr;
    if (!Scene || !Scene->IsReady() || !Terrain)
    {
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "NotReady", "服务端地形尚未就绪，请重新连接。"));
        return;
    }
    // 即使服务端已经发生施工或重新打开场景，也只核对初始世界。
    bool bMismatch = false;
    const auto Check = [&bMismatch](const TCHAR* Part, uint32 ClientCRC, uint32 ServerCRC)
    {
        if (ClientCRC == ServerCRC) return;
        bMismatch = true;
        UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven terrain mismatch: %s client=%08x server=%08x"), Part, ClientCRC, ServerCRC);
    };
    Check(TEXT("geometry"), GeometryCRC, Scene->GetSurfaceCRC());
    Check(TEXT("material"), MaterialCRC, Terrain->MaterialCRC());
    Check(TEXT("landmarks"), LandmarkCRC, Terrain->LandmarkCRC());
    Check(TEXT("environment"), EnvironmentCRC, Terrain->EnvironmentCRC());
    if (bMismatch)
    {
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "Mismatch", "星球地形、材料、地标或生态不一致，请检查游戏版本。"));
        return;
    }
    if (const auto* Connection = GetNetConnection()) CatchUpOutBytes = uint32(Connection->OutTotalBytes);
    BuildingSync->BeginSync(*TerrainSync, FSimpleDelegate::CreateUObject(this, &ThisClass::LandOnSurface));
}

void AGHInventoryPlayerController::LandOnSurface()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Home().Scene() : nullptr;
    // 从控制器绑定到地形、建筑共同追平。连接计数含协议开销及同期其他复制，按无符号数求差。
    if (const auto* Connection = GetNetConnection(); Connection && JoinStart > 0. && Scene)
    {
        const auto& G = State->GetChart().Generation;
        const uint32 Out = uint32(Connection->OutTotalBytes);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf join id=%s diameter_m=%d seed=%u player=%s rev=%d build=%d join_ms=%.3f out_bytes=%u in_bytes=%u catchup_out_bytes=%u"),
            *G.PlanetId, G.DiameterM, G.TerrainSeed, *GetName(), State->Home().Revision(), State->Structures().Revision(),
            (FPlatformTime::Seconds() - JoinStart) * 1000., Out - JoinOutBytes,
            uint32(Connection->InTotalBytes) - JoinInBytes, Out - CatchUpOutBytes);
    }
    if (!Scene || !Scene->Land(*this))
        ClientLandingFailed(NSLOCTEXT("GHPlanet", "Landing", "服务端未找到安全落点。"));
}

void AGHInventoryPlayerController::ClientLandingFailed_Implementation(const FText& Reason)
{
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Home().Fail(Reason);
}
