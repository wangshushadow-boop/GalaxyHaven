#include "Galaxy/GHPlanetLanding.h"
#include "Building/GHBuildingSync.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GameFramework/PlayerState.h"
#include "Home/GHHome.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

UGHPlanetLanding::UGHPlanetLanding()
{
    SetIsReplicatedByDefault(true);
}

void UGHPlanetLanding::MeasureJoin()
{
    if (const auto* Connection = CastChecked<APlayerController>(GetOwner())->GetNetConnection())
    {
        JoinStart = FPlatformTime::Seconds();
        JoinOutBytes = uint32(Connection->OutTotalBytes);
        JoinInBytes = uint32(Connection->InTotalBytes);
    }
}

bool UGHPlanetLanding::CanCommit() const
{
    return LandingRegion && NaturalCRC && !Deadline.bCommitted && !Deadline.TimedOut(FPlatformTime::Seconds());
}

void UGHPlanetLanding::Start(double FlightDeadline)
{
    auto& Player = *CastChecked<AGHInventoryPlayerController>(GetOwner());
    if (GetNetMode() != NM_DedicatedServer || !Player.HasAuthority() || LandingRegion || Deadline.bCommitted) return;
    Deadline.Timer.until = FlightDeadline > 0. ? FlightDeadline : FPlatformTime::Seconds() + GH::Transit::TransferSeconds;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Terrain = State ? State->Planet().Terrain() : nullptr;
    if (!Terrain || !State->Planet().Open() || !State->Planet().Error().IsEmpty())
    {
        if (GH::Planet::Role(*GetWorld()) == EGHPlanetRole::Home) return Player.Handoff.ReturnToHub();
        return Player.RejectLanding(INVTEXT("服务端无法准备降落区域，请重新连接。"));
    }

    const FVector Focus = State->Planet().Frame().ToWorld(Terrain->Landmarks().Plateau);
    // 双端从同一个整厘米中心和固定半径导出块键，客户端不能提交加载坐标。
    BeginRegion(LastRegion + 1, Focus.GridSnap(1.));
    ClientLandingRegion(LandingRegion, LandingFocus);
}

void UGHPlanetLanding::ClientLandingRegion_Implementation(int32 InRegion, FVector FocusCm)
{
    if (InRegion <= LastRegion || CastChecked<APlayerController>(GetOwner())->GetPawn()) return;
    BeginRegion(InRegion, FocusCm);
}

void UGHPlanetLanding::BeginRegion(int32 InRegion, FVector FocusCm)
{
    ReleaseRegion();
    LastRegion = LandingRegion = InRegion;
    LandingFocus = FocusCm;
    NaturalCRC.Reset();
    ConfirmedBuild = ConfirmedTerrain = INDEX_NONE;
    ConfirmedBatch = 0;
    // 区域指令、星图、初始场景与各 Actor 的碰撞可按任意顺序到达。
    GetWorld()->GetTimerManager().SetTimer(LandingTimer, this, &ThisClass::PollLanding, .05f, true, 0.f);
}

void UGHPlanetLanding::ReleaseRegion()
{
    if (auto* World = GetWorld()) World->GetTimerManager().ClearTimer(LandingTimer);
    if (auto* Scene = LandingScene.Get()) Scene->ReleaseLandingRegion(*CastChecked<APlayerController>(GetOwner()));
    LandingScene.Reset();
    LandingRegion = 0;
}

void UGHPlanetLanding::Stop()
{
    ReleaseRegion();
    if (auto* Sync = GetOwner()->FindComponentByClass<UGHBuildingSync>()) Sync->StopSync();
}

void UGHPlanetLanding::PollLanding()
{
    if (!LandingRegion || (GetNetMode() != NM_Client && GetNetMode() != NM_DedicatedServer)) return;
    auto& Player = *CastChecked<AGHInventoryPlayerController>(GetOwner());
    auto* BuildingSync = Player.FindComponentByClass<UGHBuildingSync>();
    if (Player.HasAuthority() && !GH::Home::Allowed(Player, EGHHomeRight::Visit)) return Player.Handoff.ReturnToHub();
    if (const auto* Walker = Player.GetPawn<AGHPlanetCharacter>(); Walker && Walker->GetController() == &Player)
    {
        ReleaseRegion();
        return;
    }
    if (Player.HasAuthority() && Deadline.TimedOut(FPlatformTime::Seconds()))
        return Player.RejectLanding(Deadline.bCommitted ?
            INVTEXT("落地同步超时，已保存目的地。请重新登录，无需再次支付航费。") :
            INVTEXT("星球交接已超时，请从主星重新登录。"));
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return;
    if (!State->Planet().Error().IsEmpty())
    {
        if (Player.HasAuthority() && State->Planet().Role() == EGHPlanetRole::Home) return Player.Handoff.ReturnToHub();
        return Player.RejectLanding(State->Planet().Error());
    }
    auto* Scene = State->Planet().Scene();
    if (LandingScene.IsStale() || (LandingScene.IsValid() && Scene != LandingScene.Get()))
        return Player.RejectLanding(INVTEXT("降落场景已关闭，请重新连接。"));
    if (!Scene) return;
    if (!LandingScene.IsValid())
    {
        if (!Scene->SetLandingRegion(Player, LandingRegion, LandingFocus))
            return Player.RejectLanding(INVTEXT("无法准备降落区域，请重新连接。"));
        LandingScene = Scene;
    }
    if (!Scene->IsReady()) return;

    uint32 CRC = 0;
    if (!Player.HasAuthority())
    {
        if (!NaturalCRC)
        {
            const auto Field = State->Planet().Terrain();
            if (!Field || !Scene->LandingDigest(Player, LandingRegion, true, CRC)) return;
            NaturalCRC = CRC;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing region player=%s region=%d natural=%08x"),
                *Player.GetName(), LandingRegion, CRC);
            ServerSurfaceReady(LandingRegion, State->GetChart().Generation, CRC, Field->MaterialCRC(),
                Field->LandmarkCRC(), Field->EnvironmentCRC());
        }
        const uint32 Batch = BuildingSync->ReadyBatch();
        if (!Batch || ConfirmedBatch == Batch || !State->Planet().Structures().IsReady() ||
            !AGHFieldStation::Ready(*GetWorld()) ||
            !Scene->LandingCovered(Player, BuildingSync->ConfirmedKeys()) ||
            !Scene->LandingDigest(Player, LandingRegion, false, CRC)) return;
        ConfirmedBatch = Batch;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing confirmed region=%d rev=%d terrain=%d crc=%08x player=%s batch=%u"),
            LandingRegion, State->Planet().Structures().Revision(), State->Planet().Revision(), CRC, *Player.GetName(), Batch);
        ServerSceneReady(LandingRegion, Batch, CRC);
        return;
    }

    if (!Deadline.bCommitted)
    {
        if (!NaturalCRC || !AGHFieldStation::Ready(*GetWorld()) ||
            !Scene->LandingDigest(Player, LandingRegion, true, CRC)) return;
        if (*NaturalCRC != CRC)
            return Player.RejectLanding(INVTEXT("降落区域的天然地形不一致，请检查游戏版本。"));
        if (!FGHPlayerHandoff::CommitLanding.IsBound() || !FGHPlayerHandoff::Land.IsBound())
            return Player.RejectLanding(INVTEXT("降落服务未就绪。"));
        if (!FGHPlayerHandoff::CommitLanding.Execute(Player)) return;
        Deadline.Commit(FPlatformTime::Seconds());
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing region player=%s region=%d natural=%08x"),
            *Player.GetName(), LandingRegion, CRC);
        if (const auto* Connection = Player.GetNetConnection()) CatchUpOutBytes = uint32(Connection->OutTotalBytes);
        // 收到有效回执时立即续时，避免下一次轮询跨过旧截止时间。
        BuildingSync->OnInitialPage.BindWeakLambda(this, [this](uint32 Page)
        {
            Deadline.Progress(FPlatformTime::Seconds(), Page, false);
        });
        BuildingSync->BeginSync();
    }

    // 每轴向外多保留一个块长，覆盖所有与落地球相交的整块。只允许无关施工与落地并行。
    constexpr double Radius = (GH::Planet::LandingRadiusM + GH::Planet::FHomeTerrain::ChunkSize) * 100.;
    const FBox Area = FBox::BuildAABB(LandingFocus, FVector(Radius));
    if (!ConfirmedBatch || ConfirmedBatch != BuildingSync->ReadyBatch() ||
        !Scene->LandingCovered(Player, BuildingSync->ConfirmedKeys()) ||
        !State->Planet().IsCurrentSite(ConfirmedTerrain, ConfirmedBuild, Area) ||
        !Scene->LandingDigest(Player, LandingRegion, false, CRC)) return;
    if (ConfirmedCRC != CRC)
        return Player.RejectLanding(INVTEXT("降落区域的地形、树木、建筑或残件不一致，请重新连接。"));
    LandOnSurface();
}

void UGHPlanetLanding::ServerSurfaceReady_Implementation(int32 InRegion,
    const FGHPlanetGeneration& Generation, uint32 GeometryCRC, uint32 MaterialCRC, uint32 LandmarkCRC,
    uint32 EnvironmentCRC)
{
    auto& Player = *CastChecked<AGHInventoryPlayerController>(GetOwner());
    if (GetNetMode() != NM_DedicatedServer || !LandingRegion || InRegion != LandingRegion || NaturalCRC || Player.GetPawn()) return;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Field = State ? State->Planet().Terrain() : nullptr;
    if (!Field || !(Generation == State->GetChart().Generation) || MaterialCRC != Field->MaterialCRC() ||
        LandmarkCRC != Field->LandmarkCRC() || EnvironmentCRC != Field->EnvironmentCRC())
        return Player.RejectLanding(INVTEXT("星球参数、材料、地标或生态不一致，请检查游戏版本。"));
    NaturalCRC = GeometryCRC;
}

void UGHPlanetLanding::ServerSceneReady_Implementation(int32 InRegion, uint32 Batch, uint32 RegionCRC)
{
    auto* BuildingSync = GetOwner()->FindComponentByClass<UGHBuildingSync>();
    if (GetNetMode() != NM_DedicatedServer || !LandingRegion || InRegion != LandingRegion || !Deadline.bCommitted || !Batch ||
        Batch == ConfirmedBatch || Batch != BuildingSync->ReadyBatch()) return;
    Deadline.Progress(FPlatformTime::Seconds(), 0, true);
    // 版本对来自专服冻结的批次。同修订换区时，上一批的落点确认不能复用。
    ConfirmedBatch = Batch;
    ConfirmedBuild = BuildingSync->BuildingRevision();
    ConfirmedTerrain = BuildingSync->TerrainRevision();
    ConfirmedCRC = RegionCRC;
}

void UGHPlanetLanding::LandOnSurface()
{
    auto& Player = *CastChecked<AGHInventoryPlayerController>(GetOwner());
    if (!FGHPlayerHandoff::Land.IsBound()) return Player.RejectLanding(INVTEXT("降落服务未就绪。"));
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = LandingScene.Get();
    if (!Scene || !FGHPlayerHandoff::Land.Execute(Player, *Scene))
    {
        if (!LandingRegion) return;
        // 归属已提交。保留落地区订阅，等站点就绪或其他玩家腾出位置后重新检查现场。
        GetWorld()->GetTimerManager().SetTimer(LandingTimer, this, &ThisClass::PollLanding, .5f, true);
        return;
    }
    const auto* Identity = Player.GetPlayerState<APlayerState>();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building ready player=%s rev=%d terrain=%d parts=%d region=%d crc=%08x id=%d slot=%d batch=%u"),
        *Player.GetName(), ConfirmedBuild, ConfirmedTerrain, State->Planet().Structures().Pieces().Num(), LandingRegion, ConfirmedCRC,
        Identity ? Identity->GetPlayerId() : INDEX_NONE, Player.AuthenticatedSlot(), ConfirmedBatch);
    // 从控制器绑定到地形、建筑共同追平。连接计数含协议开销及同期其他复制，按无符号数求差。
    if (const auto* Connection = Player.GetNetConnection(); Connection && JoinStart > 0.)
    {
        const auto& G = State->GetChart().Generation;
        const uint32 Out = uint32(Connection->OutTotalBytes);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf join id=%s diameter_m=%d seed=%u player=%s rev=%d build=%d join_ms=%.3f out_bytes=%u in_bytes=%u catchup_out_bytes=%u"),
            *G.PlanetId, G.DiameterM, G.TerrainSeed, *Player.GetName(), State->Planet().Revision(), State->Planet().Structures().Revision(),
            (FPlatformTime::Seconds() - JoinStart) * 1000., Out - JoinOutBytes,
            uint32(Connection->InTotalBytes) - JoinInBytes, Out - CatchUpOutBytes);
    }
    ReleaseRegion();
}
