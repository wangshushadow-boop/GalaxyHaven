#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Players/GHCharacterRecord.h"
#include "Containers/Ticker.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Galaxy/GHPlanetLanding.h"
#include "Galaxy/GHShipComponent.h"
#include "Home/GHHome.h"
#include "Economy/GHCommerce.h"
#include "Coop/GHCoopComponent.h"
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
#include "GameFramework/Pawn.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCatalog.h"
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
    if (FGHCharacterRecord::Read.IsBound() && Host->Homes.Names.IsEmpty())
        return INVTEXT("无法读取银河存档，请确认主库与到期库配套、版本正确且未被其他专服占用。");
    auto& Slot = Host->Players.FindOrAdd(Id);
    if (Slot.Current.IsEmpty() && Slot.Online.IsExplicitlyNull() && FGHCharacterRecord::Read.IsBound())
    {
        FGHCharacterRecord Saved;
        if (!FGHCharacterRecord::Read.Execute(Host->Seed, Id, Saved))
            return INVTEXT("无法读取角色存档，请检查存档版本或其他专服是否占用。");
        if (!Saved.Planet.IsEmpty())
        {
            if (!Saved.RecoverRetired(Host->Seed, Id, Host->Entry)) return INVTEXT("下架星球物资未结清，请重新登录。");
            Slot.Restore(MoveTemp(Saved));
        }
    }
    if (Host->FailedHomes.Contains(Planet) || !Host->Homes.CanEnter(Id, Planet))
    {
        Player.ReturnToHub();
        return {};
    }
    const double Deadline = Player.FlightId.IsValid() ? Slot.Flight.Deadline : 0.;
    if (Player.FlightId.IsValid()) Player.FlightPlan = Slot.Flight.Plan;
    const auto Login = Slot.Admit(Planet, Host->Entry, Player.FlightId, FPlatformTime::Seconds());
    if (Login == FGHPlayerSlot::ELogin::Refused)
        return !Slot.Online.IsExplicitlyNull() ? INVTEXT("该角色已在线。") : INVTEXT("航班或目的地无效，请重新登录。");
    // 重登转回当前星只核验一次性许可。真正换星还需复查航线。
    if (Player.FlightId.IsValid() && Slot.Current != Planet)
    {
        // 强制撤离没有付费航单，只能返回公开入口。
        if (Player.FlightPlan ? !Host->CheckFlight(Id, Slot.Current, Planet, *Player.FlightPlan,
            Slot.Offline->Inventory.Snapshot, Slot.Offline->Session.Journal).Valid() : Planet != Host->Entry)
            return INVTEXT("航线已关闭，请重新登录。");
    }
    // 先独占连接，原星快照保留到双方校验地形版本和站点成功。
    Slot.Online = &Player;
    Player.PlayerSlot = Id;
    if (Login == FGHPlayerSlot::ELogin::Redirect)
    {
        if (!GH::Players::IsLoopback(Player.GetNetConnection())) return INVTEXT("不支持远程重定向。");
        // 重启后在下次引擎调度时开星。等待期间占用槽位，禁止另一次登录抢先换星。
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(&Player, [&Player, Id](float)
        {
            auto* Galaxy = FGHGalaxyHost::For(*Player.GetWorld());
            auto* Saved = Galaxy ? Galaxy->Players.Find(Id) : nullptr;
            if (!Saved || Saved->Online.Get() != &Player) return false;
            auto* Target = Galaxy->Homes.CanEnter(Id, Saved->Current) ? Galaxy->Open(Saved->Current) : nullptr;
            const int32 Port = Target ? FGHGalaxyHost::ListeningPort(*Target) : 0;
            if (Port) Player.Transfer(Saved->Current, Port);
            else if (Galaxy->Homes.Find(Saved->Current))
            {
                // 失权或开星失败时直接在主星落地。无票交接也须限时，否则原星会一直被占用。
                Player.Landing->Start();
            }
            else Player.RejectLanding(INVTEXT("上次所在星球暂不可用，请重试。"));
            return false;
        }));
    }
    else Player.Landing->Start(Deadline);
    return {};
}

FText AGHInventoryGameMode::FinishJoin(AGHInventoryPlayerController& Player)
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Host->Players.Find(Player.PlayerSlot) : nullptr;
    if (!Slot || Slot->Online.Get() != &Player || Player.Session->IsBound())
        return INVTEXT("登录连接已失效，请重新登录。");
    const auto& Planet = GetGameState<AGHGalaxyGameState>()->GetChart().Generation.PlanetId;
    if (Player.FlightPlan && (!Slot->Offline || Host->Worlds.FindRef(Planet).Get() != GetWorld()))
        return INVTEXT("航班已失效，请重新登录。");
    if (Slot->Offline)
    {
        const auto Error = Slot->CheckArrival(*GetWorld(), Planet, Slot->Offline->Inventory.Snapshot,
            Slot->Offline->Session.Journal);
        if (!Error.IsEmpty()) return FText::FromString(Error);
    }
    if (!Slot->RestoreHome(*GetWorld(), Planet))
    {
        // 世界与角色记录不一致，禁止其他人把这一现场覆盖回原档。
        Host->SetHomeIsolation(Planet, true);
        return INVTEXT("家园设施恢复失败，已取消本次交接。");
    }
    // 恢复设施可能跨过租期。航单复核已包含两端准入，无票登录只查目的地。
    GH::Transit::FQuote Fare;
    if (Player.FlightPlan)
    {
        Fare = Host->CheckFlight(Player.PlayerSlot, Slot->Current, Planet, *Player.FlightPlan,
            Slot->Offline->Inventory.Snapshot, Slot->Offline->Session.Journal);
        if (!Fare.Valid()) return INVTEXT("航线或访问权已变更，未扣费。");
    }
    else if (Host->FailedHomes.Contains(Planet) || !Host->Homes.CanEnter(Player.PlayerSlot, Planet))
        return INVTEXT("进入权限已变更，请返回主星。");
    if (!Player.Landing->CanCommit()) return INVTEXT("星球交接已超时，请从主星重新登录。");
    auto Data = Slot->Offline ? MoveTemp(*Slot->Offline) : FGHOfflinePlayer{};
    Slot->Offline.Reset();
    // 完成最后一次准入后，票价与新落点写入同一份角色存档。此前断开仍保留原星快照。
    if (Fare.Fuel || Fare.Coins)
    {
        auto& Journal = Data.Session.Journal;
        Journal.Ship.Fuel -= Fare.Fuel;
        Journal.SettleBalance(Journal.Wallet.Balance - Fare.Coins, Journal.Wallet.PlayedMs);
    }
    Slot->Arrive(Planet, Data);
    if (!Data.Session.Camp.IsValid() && Data.Session.Journal.Production.Places[0].Order.Stage == EGHOrder::Running)
        Data.Session.Camp = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    Player.Inventory->RestorePlayer(MoveTemp(Data.Inventory));
    Player.Session->RestorePlayer(MoveTemp(Data.Session));
    Player.Session->AdvanceFarm(*Player.Inventory, true);
    Player.FindComponentByClass<UGHHomeComponent>()->Refresh();
    if (!Player.SaveCharacter()) return INVTEXT("无法保存登陆地点，已取消本次交接。");
    Player.FlightPlan.Reset();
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
    if (!Player.bWriteFailed) Player.Session->AdvanceFarm(*Player.Inventory);
    const bool bSaved = Player.SaveCharacter(true);
    Player.PlayerSlot = INDEX_NONE;
    Player.Landing->Stop();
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
        FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
        *Slot = {};
    }
    // 最后离开的可能是尚未绑定会话的乘客，其 Current 仍指向出发星。
    if (const auto* State = GetGameState<AGHGalaxyGameState>())
    {
        const auto& Planet = State->GetChart().Generation.PlanetId;
        if (Host->FailedHomes.Contains(Planet)) Host->Retire(Planet);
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
    CreateDefaultSubobject<UGHCommerceComponent>(TEXT("Commerce"));
    CreateDefaultSubobject<UGHCoopComponent>(TEXT("Coop"));
    CreateDefaultSubobject<UGHHomeComponent>(TEXT("Home"));
    CreateDefaultSubobject<UGHShipComponent>(TEXT("Ship"));
    CreateDefaultSubobject<UGHPlanetTravel>(TEXT("PlanetTravel"));
    CreateDefaultSubobject<UGHBuildingSync>(TEXT("BuildingSync"));
    Landing = CreateDefaultSubobject<UGHPlanetLanding>(TEXT("PlanetLanding"));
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
    if (GetNetMode() == NM_DedicatedServer) Landing->MeasureJoin();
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
}

// 返航和重登同样占用航班，避免客户端更换连接时原星被提前回收。
void AGHInventoryPlayerController::Transfer(const FString& Planet, int32 Port, TOptional<FGHFlightPlan> Plan)
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Host->Players.Find(PlayerSlot) : nullptr;
    auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>();
    if (!Mode || !Port || (Slot && Slot->Online.Get() != this) || !Mode->Leave(*this))
        return RejectLanding(INVTEXT("角色交接失败，请重新登录。"));

    FString URL = FString::Printf(TEXT("127.0.0.1:%d"), Port);
    // 未通过家园准入的连接只发回公开入口，不发票也不改动其他在线角色。
    if (Slot)
    {
        Slot->Flight = {FGuid::NewGuid(), Planet, FPlatformTime::Seconds() + GH::Transit::TransferSeconds, MoveTemp(Plan)};
        URL += TEXT("?GHFlight=") + Slot->Flight.Id.ToString(EGuidFormats::Digits);
    }
    auto* OldPawn = GetPawn();
    UnPossess();
    if (OldPawn) OldPawn->Destroy();
    FTimerHandle DepartureTimeout;
    GetWorldTimerManager().SetTimer(DepartureTimeout, this, &ThisClass::Disconnect, GH::Transit::TransferSeconds, false);
    ClientTravel(URL, TRAVEL_Absolute);
}

void AGHInventoryPlayerController::ReturnToHub()
{
    // 验票后、落地提交前的失败必须保留出发星，不能签发从原星免费改道的撤离票。
    if (FlightPlan && !Session->IsBound())
        return RejectLanding(INVTEXT("目的地已关闭，本次航班未结算，请重新登录。"));
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Hub = Host ? Host->Worlds.FindRef(Host->Entry).Get() : nullptr;
    if (!Hub || Hub == GetWorld()) return RejectLanding(INVTEXT("主星暂不可用，请重新登录。"));
    Transfer(Host->Entry, FGHGalaxyHost::ListeningPort(*Hub));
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

bool AGHInventoryPlayerController::CommitLanding()
{
    auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>();
    const auto Error = Mode ? Mode->FinishJoin(*this) : INVTEXT("登录服务未就绪。");
    if (Error.IsEmpty()) return true;
    if (!Session->IsBound() && GH::Planet::Role(*GetWorld()) == EGHPlanetRole::Home) ReturnToHub();
    else RejectLanding(Error);
    return false;
}

void AGHInventoryPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) Mode->Leave(*this);
    // 世界先于控制器销毁时，仍绑定的会话未完成最后一次保存。
    if (HasAuthority() && Session->IsBound()) FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
    Landing->Stop();
    Super::EndPlay(Reason);
}

void AGHInventoryPlayerController::RejectLanding(const FText& Reason)
{
    UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven landing rejected player=%s region=%d reason=%s"),
        *GetName(), Landing->Region(), *Reason.ToString());
    if (HasAuthority())
    {
        ClientLandingFailed(Reason);
        return Disconnect();
    }
    if (Landing->Region()) ServerCancelLanding(Landing->Region());
    ClientLandingFailed_Implementation(Reason);
}

void AGHInventoryPlayerController::ServerCancelLanding_Implementation(int32 InRegion)
{
    if (Landing->Region() && InRegion == Landing->Region() && !GetPawn()) Disconnect();
}

void AGHInventoryPlayerController::ClientLandingFailed_Implementation(const FText& Reason)
{
    Landing->Stop();
    if (auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>()) State->Planet().Fail(Reason);
    else GetWorld()->GameStateSetEvent.AddWeakLambda(this, [Reason](AGameStateBase* GameState)
    {
        if (auto* Galaxy = Cast<AGHGalaxyGameState>(GameState)) Galaxy->Planet().Fail(Reason);
    });
}
