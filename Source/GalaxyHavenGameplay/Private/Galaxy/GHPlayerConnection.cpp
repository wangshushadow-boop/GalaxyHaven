#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetLanding.h"
#include "Players/GHCharacterRecord.h"
#include "Containers/Ticker.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformMisc.h"
#include "Inventory/GHItemCatalog.h"
#include "TimerManager.h"

GH::Players::FIdentify GH::Players::Identify;

bool GH::Players::IsLoopback(UNetConnection* Connection)
{
    if (!Connection) return false;
    const FString Address = Connection->LowLevelGetRemoteAddress(false);
    return Address == TEXT("127.0.0.1") || Address == TEXT("::1") || Address == TEXT("::ffff:127.0.0.1");
}

FText AGHInventoryPlayerController::Join(const FString& Ticket)
{
    if (!GH::Players::Identify.IsBound()) return INVTEXT("登录服务未就绪。");
    const int32 Id = GH::Players::Identify.Execute(*this, Ticket);
    if (Id == INDEX_NONE) return INVTEXT("玩家身份无效，请检查本局玩家槽。");
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Host || !State || !State->Planet().Terrain()) return INVTEXT("目标星球未就绪，请重新连接。");
    const auto& Planet = State->GetChart().Generation.PlanetId;
    if (Host->Worlds.FindRef(Planet).Get() != GetWorld()) return INVTEXT("目标星球已关闭，请重新连接。");
    if (FGHCharacterRecord::Read.IsBound() && Host->Homes.Names.IsEmpty())
        return INVTEXT("无法读取银河存档，请确认主库与到期库配套、版本正确且未被其他专服占用。");
    auto& Slot = Host->Players.FindOrAdd(Id);
    if (auto Error = Slot.Load(Host->Seed, Id, Host->Entry); !Error.IsEmpty()) return Error;
    if (!Host->CanEnter(Id, Planet))
    {
        ReturnToHub();
        return {};
    }
    auto Login = Slot.Admit(Planet, Host->Entry, FlightId, FPlatformTime::Seconds());
    if (Login.Result == FGHPlayerSlot::ELogin::Refused)
        return !Slot.Online.IsExplicitlyNull() ? INVTEXT("该角色已在线。") : INVTEXT("航班或目的地无效，请重新登录。");
    FlightPlan = MoveTemp(Login.Plan);
    // 换星复核航线。无航单的强制撤离只能回公开入口。
    if (FlightId.IsValid() && Slot.Current != Planet)
    {
        const bool bAllowed = FlightPlan ? Host->CheckFlight(Id, Slot.Current, Planet, *FlightPlan,
            Slot.Offline->Inventory.Snapshot, Slot.Offline->Session.Journal).Valid() : Planet == Host->Entry;
        if (!bAllowed) return INVTEXT("航线已关闭，请重新登录。");
    }
    // 先独占连接，原星快照保留到双方校验地形版本和站点成功。
    Slot.Online = this;
    PlayerSlot = Id;
    if (Login.Result == FGHPlayerSlot::ELogin::Redirect)
    {
        if (!GH::Players::IsLoopback(GetNetConnection())) return INVTEXT("不支持远程重定向。");
        // 重启后在下次引擎调度时开星。等待期间占用槽位，禁止另一次登录抢先换星。
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Id](float)
        {
            auto* Galaxy = FGHGalaxyHost::For(*GetWorld());
            auto* Saved = Galaxy ? Galaxy->Players.Find(Id) : nullptr;
            if (!Saved || Saved->Online.Get() != this) return false;
            auto* Target = Galaxy->CanEnter(Id, Saved->Current) ? Galaxy->Open(Saved->Current) : nullptr;
            const int32 Port = Target ? FGHGalaxyHost::ListeningPort(*Target) : 0;
            if (Port) Transfer(Saved->Current, Port);
            else if (Galaxy->Homes.Find(Saved->Current)) Landing->Start(); // 家园不可用，限时在主星落地。
            else RejectLanding(INVTEXT("上次所在星球暂不可用，请重试。"));
            return false;
        }));
    }
    else Landing->Start(Login.Deadline);
    return {};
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
    // 必须在恢复库存前核对材料下标和装备能力。客户端不提交实际容量。
    if (!ItemsVersion || ItemsVersion != GH::Pack::ItemCatalogVersion())
        return RejectLanding(INVTEXT("物品目录版本不一致，请更新客户端与专服配置。"));
    if (!GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) return RejectLanding(INVTEXT("登录服务未就绪。"));
    if (const auto Error = Join(Ticket); !Error.IsEmpty()) return RejectLanding(Error);
}

// 返航和重登同样占用航班，避免客户端更换连接时原星被提前回收。
void AGHInventoryPlayerController::Transfer(const FString& Planet, int32 Port, TOptional<FGHFlightPlan> Plan)
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Host->Players.Find(PlayerSlot) : nullptr;
    if (!GetWorld()->GetAuthGameMode<AGHInventoryGameMode>() || !Port || (Slot && Slot->Online.Get() != this) || !Leave())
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
    Leave();
    if (auto* Connection = GetNetConnection()) Connection->Close();
}

void AGHInventoryPlayerController::Destroyed()
{
    // APlayerController 会先销毁角色再调用 GameMode::Logout，在此之前完成交接。
    Leave();
    Super::Destroyed();
}

void AGHInventoryPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    Leave();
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
