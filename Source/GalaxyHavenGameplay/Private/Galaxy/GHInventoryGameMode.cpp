#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Players/GHCharacterRecord.h"
#include "Containers/Ticker.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Home/GHHome.h"
#include "Debug/GHBusinessValidation.h"
#include "Inventory/GHItemCatalog.h"
#include "Journey/GHJourney.h"
#include "Combat/GHSwordGuard.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildingSync.h"
#include "Debug/GHDebug.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

GH::Players::FIdentify GH::Players::Identify;

bool GH::Players::IsLoopback(UNetConnection* Connection)
{
    if (!Connection) return false;
    const FString Address = Connection->LowLevelGetRemoteAddress(false);
    return Address == TEXT("127.0.0.1") || Address == TEXT("::1") || Address == TEXT("::ffff:127.0.0.1");
}

AGHInventoryGameMode::AGHInventoryGameMode()
{
    PlayerControllerClass = AGHInventoryPlayerController::StaticClass();
    GameStateClass = AGHGalaxyGameState::StaticClass();
}

FString AGHInventoryGameMode::InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId,
    const FString& Options, const FString& Portal)
{
    auto Error = Super::InitNewPlayer(NewPlayerController, UniqueId, Options, Portal);
    if (Error.IsEmpty() && UGameplayStatics::HasOption(Options, TEXT("GHFlight")))
    {
        auto& Id = CastChecked<AGHInventoryPlayerController>(NewPlayerController)->FlightId;
        if (!FGuid::ParseExact(UGameplayStatics::ParseOption(Options, TEXT("GHFlight")), EGuidFormats::Digits, Id) ||
            !Id.IsValid()) return TEXT("航班编号无效，请重新登录。");
    }
    return Error;
}

void AGHInventoryGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
    if (GetNetMode() != NM_DedicatedServer) return Super::HandleStartingNewPlayer_Implementation(NewPlayer);
    // 登录完成前不发物资、不打开场景。登录超时也走同一个断开入口。
    auto* Player = CastChecked<AGHInventoryPlayerController>(NewPlayer);
    if (Player->PlayerSlot == INDEX_NONE && !Player->Session->IsBound())
        GetWorldTimerManager().SetTimer(Player->LoginTimer, Player, &AGHInventoryPlayerController::Disconnect, 30.f, false);
}

FText AGHInventoryGameMode::Join(AGHInventoryPlayerController& Player, const FString& Ticket)
{
    if (!GH::Players::Identify.IsBound()) return INVTEXT("登录服务未就绪。");
    const int32 Id = GH::Players::Identify.Execute(Player, Ticket);
    if (Id == INDEX_NONE) return INVTEXT("玩家身份无效，请检查本局玩家槽。");
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* State = GetGameState<AGHGalaxyGameState>();
    if (!Host || !State || !State->Planet().Terrain()) return INVTEXT("目标星球未就绪，请重新连接。");
    const auto& Planet = State->GetChart().Generation.PlanetId;
    if (Host->Worlds.FindRef(Planet).Get() != GetWorld()) return INVTEXT("目标星球已关闭，请重新连接。");
    if (FGHCharacterRecord::Read.IsBound() && Host->Homes.Names.IsEmpty() &&
        (!GH::Home::LoadRegistry.IsBound() || !GH::Home::LoadRegistry.Execute(Host->Seed, Host->Homes)))
        return INVTEXT("无法读取家园产权，请检查存档。");
    auto& Slot = Host->Players.FindOrAdd(Id);
    if (Slot.Current.IsEmpty() && Slot.Online.IsExplicitlyNull() && FGHCharacterRecord::Read.IsBound())
    {
        FGHCharacterRecord Saved;
        if (!FGHCharacterRecord::Read.Execute(Host->Seed, Id, Saved))
            return INVTEXT("无法读取角色存档，请检查存档版本或其他专服是否占用。");
        if (!Saved.Planet.IsEmpty()) Slot.Restore(MoveTemp(Saved), Host->Entry);
    }
    // 失权重登仍沿用原星的库存交接，不能把箱子或工位带回主星。
    if (!Player.FlightId.IsValid() && Slot.Offline && Slot.Online.IsExplicitlyNull() &&
        !Host->Homes.CanEnter(Id, Slot.Current))
    {
        Slot.Arrive(Host->Entry, *Slot.Offline);
        Slot.Flight = {};
    }
    if (Host->FailedHomes.Contains(Planet)) return INVTEXT("家园正在恢复，请稍后重试。");
    if (!Host->Homes.CanEnter(Id, Planet))
    {
        Player.ReturnToHub();
        return {};
    }
    if (Player.FlightId.IsValid()) Player.FlightDeadline = Slot.Flight.Deadline;
    const auto Login = Slot.Admit(Planet, Host->Entry, Player.FlightId, FPlatformTime::Seconds());
    if (Login == FGHPlayerSlot::ELogin::Refused)
        return !Slot.Online.IsExplicitlyNull() ? INVTEXT("该角色已在线。") : INVTEXT("航班或目的地无效，请重新登录。");
    if (Login == FGHPlayerSlot::ELogin::Redirect)
    {
        if (!GH::Players::IsLoopback(Player.GetNetConnection())) return INVTEXT("不支持远程重定向。");
        // 重启后目标世界可能尚未创建，和普通登船一样在网络分发结束后再开星。
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(&Player, [&Player, Id](float)
        {
            auto* Galaxy = FGHGalaxyHost::For(*Player.GetWorld());
            const auto* Saved = Galaxy ? Galaxy->Players.Find(Id) : nullptr;
            auto* Home = Saved && Galaxy->Homes.CanEnter(Id, Saved->Current) ?
                Galaxy->Open(Saved->Current) : nullptr;
            const int32 Port = Home ? FGHGalaxyHost::ListeningPort(*Home) : 0;
            if (Port) Player.ClientTravel(FString::Printf(TEXT("127.0.0.1:%d"), Port), TRAVEL_Absolute);
            else Player.RejectLanding(INVTEXT("上次所在星球暂不可用，请重试。"));
            return false;
        }));
        return {};
    }
    if (Player.FlightId.IsValid())
    {
        const auto* Catalog = GetDefault<UGHPlanetCatalog>();
        const auto* Entry = Catalog->Find(Host->Entry);
        if (!Entry || !Catalog->CanFly(Slot.Current, Planet, Entry->Role == EGHPlanetRole::TestHome))
            return INVTEXT("航线已关闭，请重新登录。");
    }
    // 先独占连接，原星快照保留到双方校验地形版本和站点成功。
    Slot.Online = &Player;
    Player.PlayerSlot = Id;
    State->Planet().Open();
    return State->Planet().Error();
}

FText AGHInventoryGameMode::FinishJoin(AGHInventoryPlayerController& Player)
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Host->Players.Find(Player.PlayerSlot) : nullptr;
    if (!Slot || Slot->Online.Get() != &Player || Player.Session->IsBound())
        return INVTEXT("登录连接已失效，请重新登录。");
    const auto& Planet = GetGameState<AGHGalaxyGameState>()->GetChart().Generation.PlanetId;
    if (Host->FailedHomes.Contains(Planet) || !Host->Homes.CanEnter(Player.PlayerSlot, Planet)) return INVTEXT("进入权限已变更，请返回主星。");
    if (Slot->Offline)
    {
        const auto Error = Slot->CheckArrival(*GetWorld(), Planet, Slot->Offline->Inventory.Snapshot,
            Slot->Offline->Session.Journal);
        if (!Error.IsEmpty()) return FText::FromString(Error);
    }
    if (!Slot->RestoreHome(*GetWorld(), Planet)) return INVTEXT("家园设施恢复失败，已取消本次交接。");
    auto Data = Slot->Offline ? MoveTemp(*Slot->Offline) : FGHOfflinePlayer{};
    Slot->Offline.Reset();
    Slot->Arrive(Planet, Data);
    if (!Data.Session.Camp.IsValid() && Data.Session.Journal.Production.Places[0].Order.Stage == EGHOrder::Running)
        Data.Session.Camp = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    Player.Inventory->RestorePlayer(MoveTemp(Data.Inventory));
    Player.Session->RestorePlayer(MoveTemp(Data.Session));
    Player.FindComponentByClass<UGHHomeComponent>()->Refresh();
    if (!Player.SaveCharacter()) return INVTEXT("无法保存登陆地点，已取消本次交接。");
    if (FGHCharacterRecord::Write.IsBound())
        FWorldDelegates::OnWorldPostActorTick.AddUObject(&Player, &AGHInventoryPlayerController::AfterSimulation);
    return {};
}

bool AGHInventoryGameMode::Leave(AGHInventoryPlayerController& Player)
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Host->Players.Find(Player.PlayerSlot) : nullptr;
    if (!Slot || Slot->Online.Get(true) != &Player) return true;
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(&Player);
    const bool bSaved = Player.SaveCharacter(true);
    Player.PlayerSlot = INDEX_NONE;
    Player.StopSync();
    // 准备中断时原星快照仍有效，只有提交过的会话才需写回。
    if (Player.Session->IsBound())
    {
        auto& Data = Slot->Offline.Emplace();
        Player.Session->ReleasePlayer(Data.Session);
        Player.Inventory->ReleasePlayer(Data.Inventory);
    }
    Slot->Online.Reset();
    // 写入失败的内存候选不能用于下次登录。重读上次完整提交，避免重复扣货或发奖。
    if (!bSaved)
    {
        const FString PlanetId = Slot->Current;
        *Slot = {};
        if (Host->FailedHomes.Contains(PlanetId) && Host->Vacant(PlanetId)) Host->Retire(PlanetId);
    }
    return bSaved;
}

FString AGHInventoryGameMode::CheckOfflineLimits(int32 Wood, int32 Material) const
{
    const auto* Host = FGHGalaxyHost::For(*GetWorld());
    const auto* State = GetGameState<AGHGalaxyGameState>();
    if (!Host || !State) return {};
    const auto& Planet = State->GetChart().Generation.PlanetId;
    for (const auto& Pair : Host->Players)
    {
        const auto& Slot = Pair.Value;
        if (Slot.Current == Planet) // 本星在线玩家已由调用方检查。
        {
            if (!Slot.Offline) continue;
            if (auto Error = GH::Debug::ValidateLimits(Slot.Offline->Inventory.Snapshot,
                Slot.Offline->Session.Journal, Wood, Material); !Error.IsEmpty()) return Error;
        }
        else if (const auto* Local = Slot.Holds.Find(Planet))
        {
            // 离星玩家的背包归当前世界管理，本星只保有箱子。再次抵达时还会复核随身物品。
            FGHInventorySnapshot Chest;
            Chest.WoodLimit = Wood;
            Chest.MaterialLimit = Material;
            const auto* Owner = Slot.Online.Get();
            Chest.bFreeTerrain = Slot.Offline ? Slot.Offline->Inventory.Snapshot.bFreeTerrain :
                Owner && Owner->Inventory->GetSnapshot().bFreeTerrain;
            Chest.Chest = Local->Chest;
            if (auto Error = GH::Debug::ValidateLimits(Chest, {}, Wood, Material); !Error.IsEmpty()) return Error;
        }
    }
    return {};
}

bool AGHInventoryGameMode::PlayerCanRestart_Implementation(APlayerController* Player)
{
    // 等待同步期间也会收到引擎的重生请求。专服只在现场确认后通过 Land 分配角色。
    return GetNetMode() != NM_DedicatedServer && Super::PlayerCanRestart_Implementation(Player);
}

void AGHInventoryGameMode::Logout(AController* Exiting)
{
    if (auto* Player = Cast<AGHInventoryPlayerController>(Exiting)) Leave(*Player);
    Super::Logout(Exiting);
    if (GetNetMode() != NM_DedicatedServer) return;
    // Logout 内离开的控制器可能仍在世界列表里。下一帧再看现场，期间新连接也会阻止卸载。
    if (auto* State = GetGameState<AGHGalaxyGameState>())
    {
        const TWeakObjectPtr<AGHHomeScene> Closing = State->Planet().Scene();
        GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(State, [State, Closing]
        {
            if (Closing.IsValid() && Closing.Get() == State->Planet().Scene()) State->Planet().Close();
        }));
    }
}

AGHInventoryPlayerController::AGHInventoryPlayerController()
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    CreateDefaultSubobject<UGHDebugComponent>(TEXT("DebugTools"));
#endif
    CreateDefaultSubobject<UGHHomeComponent>(TEXT("Home"));
    CreateDefaultSubobject<UGHPlanetTravel>(TEXT("PlanetTravel"));
    BuildingSync = CreateDefaultSubobject<UGHBuildingSync>(TEXT("BuildingSync"));
    CreateDefaultSubobject<UGHBlueprintComponent>(TEXT("Blueprints"));
    Inventory = CreateDefaultSubobject<UGHInventoryComponent>(TEXT("Inventory"));
    Session = CreateDefaultSubobject<UGHPlayerSession>(TEXT("PlayerSession"));
    CreateDefaultSubobject<UGHJourney>(TEXT("Journey"));
    CreateDefaultSubobject<UGHSwordGuard>(TEXT("SwordGuard"));
}

void AGHInventoryPlayerController::BeginPlay()
{
    if (GetNetMode() == NM_Client && IsLocalController())
    {
        // 凭据不进连接 URL、命令行和日志，也不发往远程服务器。
        FString Ticket;
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
        if (GH::Players::IsLoopback(GetNetConnection()))
            Ticket = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_PLAYER_TICKET"));
#endif
        ServerIdentify(Ticket, GH::Pack::ItemCatalogVersion());
    }
    Super::BeginPlay();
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

void AGHInventoryPlayerController::ServerIdentify_Implementation(const FString& Ticket, int32 ItemsVersion)
{
    if (!LoginTimer.IsValid()) return;
    GetWorldTimerManager().ClearTimer(LoginTimer);
    auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>();
    // 必须在恢复库存前核对材料下标和装备能力。客户端不提交实际容量。
    if (!ItemsVersion || ItemsVersion != GH::Pack::ItemCatalogVersion())
        return RejectLanding(INVTEXT("物品目录版本不一致，请更新客户端与专服配置。"));
    if (!Mode) return RejectLanding(INVTEXT("登录服务未就绪。"));
    if (const auto Error = Mode->Join(*this, Ticket); !Error.IsEmpty()) return RejectLanding(Error);
    if (PlayerSlot != INDEX_NONE) ChooseLanding(); // 入口重定向不分配角色。
}

// 已认证的乘客在交接前或游玩中失去权限，直接沿用普通主星重登流程。
void AGHInventoryPlayerController::ReturnToHub()
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>();
    auto* Hub = Host ? Host->Worlds.FindRef(Host->Entry).Get() : nullptr;
    const int32 Port = Hub ? FGHGalaxyHost::ListeningPort(*Hub) : 0;
    if (!Mode || !Port || Hub == GetWorld() || !Mode->Leave(*this))
        return RejectLanding(INVTEXT("家园访问权已失效，请重新登录返回主星。"));
    auto* OldPawn = GetPawn();
    UnPossess();
    if (OldPawn) OldPawn->Destroy();
    FTimerHandle Timeout;
    GetWorldTimerManager().SetTimer(Timeout, this, &ThisClass::Disconnect, 30.f, false);
    ClientTravel(FString::Printf(TEXT("127.0.0.1:%d"), Port), TRAVEL_Absolute);
}

void AGHInventoryPlayerController::Disconnect()
{
    if (!HasAuthority()) return;
    GetWorldTimerManager().ClearTimer(LoginTimer);
    if (auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) Mode->Leave(*this);
    if (auto* Connection = GetNetConnection()) Connection->Close();
}

void AGHInventoryPlayerController::Destroyed()
{
    // APlayerController 会先销毁角色再调用 GameMode::Logout，在此之前完成交接。
    if (auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) Mode->Leave(*this);
    Super::Destroyed();
}

void AGHInventoryPlayerController::ChooseLanding()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Terrain = State ? State->Planet().Terrain() : nullptr;
    if (!Terrain || !State->Planet().Scene())
    {
        RejectLanding(INVTEXT("服务端无法准备降落区域，请重新连接。"));
        return;
    }

    const FVector Focus = State->Planet().Frame().ToWorld(Terrain->Landmarks().Plateau);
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
    ConfirmedBatch = 0;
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
}

void AGHInventoryPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) Mode->Leave(*this);
    StopSync();
    Super::EndPlay(Reason);
}

void AGHInventoryPlayerController::PollLanding()
{
    if (!LandingRegion) return;
    if (FlightDeadline > 0. && !bNaturalVerified && FPlatformTime::Seconds() >= FlightDeadline)
        return RejectLanding(INVTEXT("航班已超时，请重新登录回到出发星球。"));
    if (const auto* Walker = GetPawn<AGHPlanetCharacter>(); Walker && Walker->GetController() == this)
    {
        ReleaseRegion();
        return;
    }
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return;
    if (!State->Planet().Error().IsEmpty())
    {
        RejectLanding(State->Planet().Error());
        return;
    }
    auto* Scene = State->Planet().Scene();
    if (LandingScene.IsStale() || (LandingScene.IsValid() && Scene != LandingScene.Get()))
    {
        RejectLanding(INVTEXT("降落场景已关闭，请重新连接。"));
        return;
    }
    if (!Scene) return;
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

    const int32 Build = State->Planet().Structures().Revision();
    const int32 Terrain = State->Planet().Revision();
    uint32 CRC = 0;
    if (!HasAuthority())
    {
        if (!NaturalCRC)
        {
            const auto Field = State->Planet().Terrain();
            if (!Field || !Scene->LandingDigest(*this, LandingRegion, true, CRC)) return;
            NaturalCRC = CRC;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing region player=%s region=%d natural=%08x"),
                *GetName(), LandingRegion, CRC);
            ServerSurfaceReady(LandingRegion, State->GetChart().Generation, CRC, Field->MaterialCRC(),
                Field->LandmarkCRC(), Field->EnvironmentCRC());
        }
        const uint32 Batch = BuildingSync->ReadyBatch();
        if (!Batch || ConfirmedBatch == Batch || !State->Planet().Structures().IsReady() ||
            !AGHFieldStation::Ready(*GetWorld()) ||
            !Scene->LandingCovered(*this, BuildingSync->ConfirmedKeys()) ||
            !Scene->LandingDigest(*this, LandingRegion, false, CRC)) return;
        ConfirmedBatch = Batch;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing confirmed region=%d rev=%d terrain=%d crc=%08x player=%s batch=%u"),
            LandingRegion, Build, Terrain, CRC, *GetName(), Batch);
        ServerSceneReady(LandingRegion, Batch, CRC);
        return;
    }

    if (!bNaturalVerified)
    {
        if (!NaturalCRC || !AGHFieldStation::Ready(*GetWorld()) ||
            !Scene->LandingDigest(*this, LandingRegion, true, CRC)) return;
        if (*NaturalCRC != CRC)
        {
            RejectLanding(INVTEXT("降落区域的天然地形不一致，请检查游戏版本。"));
            return;
        }
        auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>();
        if (!Mode) return RejectLanding(INVTEXT("登录服务未就绪。"));
        if (!GH::Home::Allowed(*this, EGHHomeRight::Visit)) return ReturnToHub();
        if (const auto Error = Mode->FinishJoin(*this); !Error.IsEmpty()) return RejectLanding(Error);
        bNaturalVerified = true;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing region player=%s region=%d natural=%08x"),
            *GetName(), LandingRegion, CRC);
        if (!bSyncStarted)
        {
            bSyncStarted = true;
            if (const auto* Connection = GetNetConnection()) CatchUpOutBytes = uint32(Connection->OutTotalBytes);
            BuildingSync->BeginSync();
        }
    }

    // 每轴向外多保留一个块长，覆盖所有与落地球相交的整块。只允许无关施工与落地并行。
    constexpr double Radius = (GH::Planet::LandingRadiusM + GH::Planet::FHomeTerrain::ChunkSize) * 100.;
    const FBox Area = FBox::BuildAABB(LandingFocus, FVector(Radius));
    if (!ConfirmedBatch || ConfirmedBatch != BuildingSync->ReadyBatch() ||
        !Scene->LandingCovered(*this, BuildingSync->ConfirmedKeys()) ||
        !State->Planet().IsCurrentSite(ConfirmedTerrain, ConfirmedBuild, Area) ||
        !Scene->LandingDigest(*this, LandingRegion, false, CRC)) return;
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
    const auto Field = State ? State->Planet().Terrain() : nullptr;
    if (!Field || !(Generation == State->GetChart().Generation) || MaterialCRC != Field->MaterialCRC() ||
        LandmarkCRC != Field->LandmarkCRC() || EnvironmentCRC != Field->EnvironmentCRC())
    {
        RejectLanding(INVTEXT("星球参数、材料、地标或生态不一致，请检查游戏版本。"));
        return;
    }
    NaturalCRC = GeometryCRC;
}

void AGHInventoryPlayerController::ServerSceneReady_Implementation(int32 InRegion, uint32 Batch, uint32 RegionCRC)
{
    if (!LandingRegion || InRegion != LandingRegion || !NaturalCRC || GetPawn() || !Batch ||
        Batch == ConfirmedBatch || Batch != BuildingSync->ReadyBatch()) return;
    // 版本对来自专服冻结的批次。同修订换区时，上一批的落点确认不能复用。
    ConfirmedBatch = Batch;
    ConfirmedBuild = BuildingSync->BuildingRevision();
    ConfirmedTerrain = BuildingSync->TerrainRevision();
    ConfirmedCRC = RegionCRC;
}

void AGHInventoryPlayerController::LandOnSurface()
{
    if (!GH::Home::Allowed(*this, EGHHomeRight::Visit)) return ReturnToHub();
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = LandingScene.Get();
    if (!Scene->Land(*this))
    {
        // 归属已提交。保留落地区订阅，等站点就绪或其他玩家腾出位置后重新检查现场。
        GetWorldTimerManager().SetTimer(LandingTimer, this, &ThisClass::PollLanding, .5f, true);
        return;
    }
    const auto* Identity = GetPlayerState<APlayerState>();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building ready player=%s rev=%d terrain=%d parts=%d region=%d crc=%08x id=%d slot=%d batch=%u"),
        *GetName(), ConfirmedBuild, ConfirmedTerrain, State->Planet().Structures().Pieces().Num(), LandingRegion, ConfirmedCRC,
        Identity ? Identity->GetPlayerId() : INDEX_NONE, PlayerSlot, ConfirmedBatch);
    // 从控制器绑定到地形、建筑共同追平。连接计数含协议开销及同期其他复制，按无符号数求差。
    if (const auto* Connection = GetNetConnection(); Connection && JoinStart > 0.)
    {
        const auto& G = State->GetChart().Generation;
        const uint32 Out = uint32(Connection->OutTotalBytes);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet perf join id=%s diameter_m=%d seed=%u player=%s rev=%d build=%d join_ms=%.3f out_bytes=%u in_bytes=%u catchup_out_bytes=%u"),
            *G.PlanetId, G.DiameterM, G.TerrainSeed, *GetName(), State->Planet().Revision(), State->Planet().Structures().Revision(),
            (FPlatformTime::Seconds() - JoinStart) * 1000., Out - JoinOutBytes,
            uint32(Connection->InTotalBytes) - JoinInBytes, Out - CatchUpOutBytes);
    }
    ReleaseRegion();
}

void AGHInventoryPlayerController::RejectLanding(const FText& Reason)
{
    UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven landing rejected player=%s region=%d reason=%s"),
        *GetName(), LandingRegion, *Reason.ToString());
    if (HasAuthority())
    {
        ClientLandingFailed(Reason);
        return Disconnect();
    }
    if (LandingRegion) ServerCancelLanding(LandingRegion);
    StopSync();
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Planet().Fail(Reason);
}

void AGHInventoryPlayerController::ServerCancelLanding_Implementation(int32 InRegion)
{
    if (LandingRegion && InRegion == LandingRegion && !GetPawn()) Disconnect();
}

void AGHInventoryPlayerController::ClientLandingFailed_Implementation(const FText& Reason)
{
    StopSync();
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Planet().Fail(Reason);
    else GetWorld()->GameStateSetEvent.AddWeakLambda(this, [Reason](AGameStateBase* GameState)
    {
        if (auto* Galaxy = Cast<AGHGalaxyGameState>(GameState)) Galaxy->Planet().Fail(Reason);
    });
}
