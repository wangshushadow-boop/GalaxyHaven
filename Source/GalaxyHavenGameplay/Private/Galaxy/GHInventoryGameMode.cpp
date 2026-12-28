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
#include "Planet/GHFallenRock.h"
#include "Planet/GHPlanetCharacter.h"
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
        auto* Player = CastChecked<AGHInventoryPlayerController>(NewPlayer);
        if (!Player->GetPawn() && !Player->LastRegion)
        {
            if (auto* State = GetGameState<AGHGalaxyGameState>()) State->Home().Open();
            Player->ChooseLanding(true);
        }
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
    if (auto* Player = Cast<AGHInventoryPlayerController>(Exiting)) Player->StopSync();
    Super::Logout(Exiting);
    if (GetNetMode() != NM_DedicatedServer) return;
    // Logout 内离开的控制器可能仍在世界列表里。下一帧再看现场，期间新连接也会阻止卸载。
    if (auto* State = GetGameState<AGHGalaxyGameState>())
    {
        const TWeakObjectPtr<AGHHomeScene> Closing = State->Home().Scene();
        GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(State, [State, Closing]
        {
            if (Closing.IsValid() && Closing.Get() == State->Home().Scene()) State->Home().Close();
        }));
    }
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
    if (GetNetMode() != NM_DedicatedServer) return;
    if (const auto* Connection = GetNetConnection())
    {
        JoinStart = FPlatformTime::Seconds();
        JoinOutBytes = uint32(Connection->OutTotalBytes);
        JoinInBytes = uint32(Connection->InTotalBytes);
    }
}

void AGHInventoryPlayerController::ChooseLanding(bool bTryPeer)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Terrain = State ? State->Home().Terrain() : nullptr;
    if (!Terrain || !State->Home().Scene())
    {
        RejectLanding(INVTEXT("服务端无法准备降落区域，请重新连接。"));
        return;
    }

    LandingPeer.Reset();
    FVector Focus = GH::Planet::HomeCenter + Terrain->Landmarks().Plateau * 100.;
    if (bTryPeer)
    {
        for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        {
            auto* Peer = It->IsValid() ? It->Get()->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!IsValid(Peer) || Peer->Health() <= 0) continue;
            Focus = Peer->GetActorLocation();
            LandingPeer = Peer;
            break;
        }
    }
    // 双端从同一个整厘米中心和固定半径导出块键，客户端不能提交加载坐标。
    BeginRegion(LastRegion + 1, Focus.GridSnap(1.));
    ClientLandingRegion(LandingRegion, LandingFocus);
}

void AGHInventoryPlayerController::ClientLandingRegion_Implementation(int32 InRegion, FVector FocusCm)
{
    if (InRegion <= LastRegion || GetPawn()) return;
    BeginRegion(InRegion, FocusCm);
}

void AGHInventoryPlayerController::BeginRegion(int32 InRegion, FVector FocusCm)
{
    ReleaseRegion();
    LastRegion = LandingRegion = InRegion;
    LandingFocus = FocusCm;
    NaturalCRC.Reset();
    bNaturalVerified = false;
    ConfirmedBuild = ConfirmedTerrain = INDEX_NONE;
    // 区域指令、星图、初始场景与各 Actor 的碰撞可按任意顺序到达。
    GetWorldTimerManager().SetTimer(LandingTimer, this, &ThisClass::PollLanding, .05f, true, 0.f);
}

void AGHInventoryPlayerController::ReleaseRegion()
{
    if (auto* World = GetWorld()) World->GetTimerManager().ClearTimer(LandingTimer);
    if (auto* Scene = LandingScene.Get()) Scene->ReleaseLandingRegion(*this);
    LandingScene.Reset();
    LandingRegion = 0;
}

void AGHInventoryPlayerController::StopSync()
{
    ReleaseRegion();
    BuildingSync->StopSync();
    TerrainSync->StopSync();
}

void AGHInventoryPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    StopSync();
    Super::EndPlay(Reason);
}

bool AGHInventoryPlayerController::LostLandingPeer() const
{
    if (LandingPeer.IsExplicitlyNull()) return false;
    const auto* Peer = LandingPeer.Get();
    return !Peer || !Peer->GetController() || Peer->Health() <= 0 ||
        FVector::DistSquared(Peer->GetActorLocation(), LandingFocus) > FMath::Square(400.);
}

void AGHInventoryPlayerController::PollLanding()
{
    if (!LandingRegion) return;
    if (const auto* Walker = GetPawn<AGHPlanetCharacter>(); Walker && Walker->GetController() == this)
    {
        ReleaseRegion();
        return;
    }
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return;
    if (!State->Home().Error().IsEmpty())
    {
        RejectLanding(State->Home().Error());
        return;
    }
    auto* Scene = State->Home().Scene();
    if (LandingScene.IsStale() || (LandingScene.IsValid() && Scene != LandingScene.Get()))
    {
        RejectLanding(INVTEXT("降落场景已关闭，请重新连接。"));
        return;
    }
    if (!Scene) return;
    // 只重选本连接的目标。旧区域不再保留，已经发出的地形和建筑仍按原批次追平。
    if (HasAuthority() && LostLandingPeer()) return ChooseLanding(false);
    if (!LandingScene.IsValid())
    {
        if (!Scene->SetLandingRegion(*this, LandingRegion, LandingFocus))
        {
            RejectLanding(INVTEXT("无法准备降落区域，请重新连接。"));
            return;
        }
        LandingScene = Scene;
    }
    if (!Scene->IsReady()) return;

    const int32 Build = State->Structures().Revision();
    const int32 Terrain = State->Home().Revision();
    uint32 CRC = 0;
    if (!HasAuthority())
    {
        if (!NaturalCRC)
        {
            const auto Field = State->Home().Terrain();
            if (!Field || !Scene->LandingDigest(*this, LandingRegion, true, CRC)) return;
            NaturalCRC = CRC;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing region player=%s region=%d natural=%08x"),
                *GetName(), LandingRegion, CRC);
            ServerSurfaceReady(LandingRegion, State->GetChart().Generation, CRC, Field->MaterialCRC(),
                Field->LandmarkCRC(), Field->EnvironmentCRC());
        }
        if ((ConfirmedBuild == Build && ConfirmedTerrain == Terrain) || !State->Structures().IsReady() ||
            !TerrainSync->CollisionReady(Terrain) || !Scene->LandingDigest(*this, LandingRegion, false, CRC)) return;
        ConfirmedBuild = Build;
        ConfirmedTerrain = Terrain;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing confirmed region=%d rev=%d terrain=%d crc=%08x"),
            LandingRegion, Build, Terrain, CRC);
        ServerSceneReady(LandingRegion, Build, Terrain, CRC);
        return;
    }

    if (!bNaturalVerified)
    {
        if (!NaturalCRC || !Scene->LandingDigest(*this, LandingRegion, true, CRC)) return;
        if (*NaturalCRC != CRC)
        {
            RejectLanding(INVTEXT("降落区域的天然地形不一致，请检查游戏版本。"));
            return;
        }
        bNaturalVerified = true;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing region player=%s region=%d natural=%08x"),
            *GetName(), LandingRegion, CRC);
        if (!bSyncStarted)
        {
            bSyncStarted = true;
            if (const auto* Connection = GetNetConnection()) CatchUpOutBytes = uint32(Connection->OutTotalBytes);
            BuildingSync->BeginSync(*TerrainSync);
        }
    }

    // 每轴向外多保留一个块长，覆盖所有与落地球相交的整块。只允许无关施工与落地并行。
    constexpr double Radius = (GH::Planet::LandingRadiusM + GH::Planet::FHomeTerrain::ChunkSize) * 100.;
    const FBox Area = FBox::BuildAABB(LandingFocus, FVector(Radius));
    if (!State->Home().IsCurrentSite(ConfirmedTerrain, ConfirmedBuild, Area) ||
        !Scene->LandingDigest(*this, LandingRegion, false, CRC)) return;
    if (ConfirmedTerrain != Terrain)
    {
        // 落石会离开最初施工的区块。只要更新的刚体已经进入落地区，仍要等该连接追平。
        for (const auto& Ref : Scene->GetRocks())
        {
            const auto* Rock = Ref.Get();
            if (!Rock || (Rock->ReleaseRevision() > ConfirmedTerrain &&
                Rock->GetComponentsBoundingBox().Intersect(Area))) return;
        }
    }
    if (ConfirmedCRC != CRC)
    {
        RejectLanding(INVTEXT("降落区域的地形、树木、建筑或残件不一致，请重新连接。"));
        return;
    }
    LandOnSurface();
}

void AGHInventoryPlayerController::ServerSurfaceReady_Implementation(int32 InRegion,
    const FGHPlanetGeneration& Generation, uint32 GeometryCRC, uint32 MaterialCRC, uint32 LandmarkCRC,
    uint32 EnvironmentCRC)
{
    if (!LandingRegion || InRegion != LandingRegion || NaturalCRC || GetPawn()) return;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Field = State ? State->Home().Terrain() : nullptr;
    if (!Field || !(Generation == State->GetChart().Generation) || MaterialCRC != Field->MaterialCRC() ||
        LandmarkCRC != Field->LandmarkCRC() || EnvironmentCRC != Field->EnvironmentCRC())
    {
        RejectLanding(INVTEXT("星球参数、材料、地标或生态不一致，请检查游戏版本。"));
        return;
    }
    NaturalCRC = GeometryCRC;
}

void AGHInventoryPlayerController::ServerSceneReady_Implementation(int32 InRegion, int32 Build, int32 Terrain,
    uint32 RegionCRC)
{
    if (!LandingRegion || InRegion != LandingRegion || !NaturalCRC || GetPawn() ||
        (ConfirmedBuild == Build && ConfirmedTerrain == Terrain)) return;
    // 两个同步组件和控制器共用可靠通道。只接受这条连接确已收齐的版本对，落地前再复核区域。
    if (!BuildingSync->Confirmed(Build, Terrain)) return;
    ConfirmedBuild = Build;
    ConfirmedTerrain = Terrain;
    ConfirmedCRC = RegionCRC;
}

void AGHInventoryPlayerController::LandOnSurface()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = LandingScene.Get();
    if (!Scene->Land(*this))
    {
        if (!LandingPeer.IsExplicitlyNull()) ChooseLanding(false);
        else RejectLanding(INVTEXT("服务端未找到安全落点。"));
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building ready player=%s rev=%d terrain=%d parts=%d region=%d crc=%08x"),
        *GetName(), ConfirmedBuild, ConfirmedTerrain, State->Structures().Pieces().Num(), LandingRegion, ConfirmedCRC);
    // 从控制器绑定到地形、建筑共同追平。连接计数含协议开销及同期其他复制，按无符号数求差。
    if (const auto* Connection = GetNetConnection(); Connection && JoinStart > 0.)
    {
        const auto& G = State->GetChart().Generation;
        const uint32 Out = uint32(Connection->OutTotalBytes);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf join id=%s diameter_m=%d seed=%u player=%s rev=%d build=%d join_ms=%.3f out_bytes=%u in_bytes=%u catchup_out_bytes=%u"),
            *G.PlanetId, G.DiameterM, G.TerrainSeed, *GetName(), State->Home().Revision(), State->Structures().Revision(),
            (FPlatformTime::Seconds() - JoinStart) * 1000., Out - JoinOutBytes,
            uint32(Connection->InTotalBytes) - JoinInBytes, Out - CatchUpOutBytes);
    }
    ReleaseRegion();
}

void AGHInventoryPlayerController::RejectLanding(const FText& Reason)
{
    UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven landing rejected player=%s region=%d reason=%s"),
        *GetName(), LandingRegion, *Reason.ToString());
    if (!HasAuthority() && LandingRegion) ServerCancelLanding(LandingRegion);
    StopSync();
    if (HasAuthority()) ClientLandingFailed(Reason);
    else if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Home().Fail(Reason);
}

void AGHInventoryPlayerController::ServerCancelLanding_Implementation(int32 InRegion)
{
    if (LandingRegion && InRegion == LandingRegion && !GetPawn()) StopSync();
}

void AGHInventoryPlayerController::ClientLandingFailed_Implementation(const FText& Reason)
{
    StopSync();
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Home().Fail(Reason);
    else GetWorld()->GameStateSetEvent.AddWeakLambda(this, [Reason](AGameStateBase* GameState)
    {
        if (auto* Galaxy = Cast<AGHGalaxyGameState>(GameState)) Galaxy->Home().Fail(Reason);
    });
}
