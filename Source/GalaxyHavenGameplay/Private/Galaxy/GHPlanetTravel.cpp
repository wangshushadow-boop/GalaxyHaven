#include "Galaxy/GHPlanetTravel.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "TimerManager.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCatalog.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Planet/GHPlanetCharacter.h"

UGHPlanetTravel::UGHPlanetTravel()
{
    SetIsReplicatedByDefault(true);
}

void UGHPlanetTravel::Visit(const FString& Planet)
{
    if (bWaiting || GetNetMode() != NM_Client || !GetDefault<UGHPlanetCatalog>()->Find(Planet)) return;
    const auto* PC = Cast<APlayerController>(GetOwner());
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!PC || !PC->GetPawn() || !State) return;
    const auto& Chart = State->GetChart();
    if (!GetDefault<UGHPlanetCatalog>()->CanFly(Chart.Generation.PlanetId, Planet, Chart.HasTestHome()))
    {
        Feedback = INVTEXT("没有直达航班，请经中央主星中转。");
        return;
    }
    if (!AGHFieldStation::AtPort(*PC->GetPawn()))
    {
        const auto& Local = State->Planet();
        const auto Terrain = Local.Terrain();
        const double Meters = Terrain ? FVector::Distance(PC->GetPawn()->GetActorLocation(),
            Local.Frame().ToWorld(Terrain->Landmarks().Port)) * .01 : 0.;
        Feedback = FText::FromString(FString::Printf(TEXT("请靠近星港登船区，距星港 %.1f 米。"), Meters));
        return;
    }
    bWaiting = true;
    Feedback = INVTEXT("正在准备目标星球…");
    ServerVisit(Planet);
}

void UGHPlanetTravel::ClientRefused_Implementation(const FText& Reason)
{
    bWaiting = false;
    Feedback = Reason;
}

void UGHPlanetTravel::ServerVisit_Implementation(const FString& Planet)
{
    if (bLaunching) return;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || GetNetMode() != NM_DedicatedServer || !GetDefault<UGHPlanetCatalog>()->Find(Planet) ||
        State->GetChart().Generation.PlanetId == Planet) return ClientRefused(INVTEXT("目的地不可用"));
    // 不在网络分发或世界遍历期间增加引擎世界上下文。
    bLaunching = true;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Planet](float)
    {
        Depart(Planet);
        bLaunching = false;
        return false;
    }));
}

void UGHPlanetTravel::Depart(const FString& Planet)
{
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC ? FGHGalaxyHost::For(*PC->GetWorld()) : nullptr;
    auto* Slot = Host ? Host->Players.Find(PC->PlayerSlot) : nullptr;
    auto* Mode = GetWorld()->GetAuthGameMode<AGHInventoryGameMode>();
    auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    if (!Mode || !Slot || Slot->Online.Get() != PC || !PC->Session->IsBound() || !Pawn || Pawn->Health() <= 0 ||
        !Pawn->Actions().Allows(EGHMotion::Interact) || !GH::Players::IsLoopback(PC->GetNetConnection()))
        return ClientRefused(INVTEXT("当前无法离开星球"));
    if (Slot->Flight.Id.IsValid()) return ClientRefused(INVTEXT("正在换星，请稍候"));
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Entry = Catalog->Find(Host->Entry);
    if (!Entry || Host->Worlds.FindRef(Slot->Current).Get() != GetWorld() ||
        !Catalog->CanFly(Slot->Current, Planet, Entry->Role == EGHPlanetRole::TestHome))
        return ClientRefused(INVTEXT("航线不可用，请经中央主星中转。"));
    if (!AGHFieldStation::AtPort(*Pawn)) return ClientRefused(INVTEXT("请在星港登船区出发。"));
    if (!Host->Homes.CanEnter(PC->PlayerSlot, Planet)) return ClientRefused(INVTEXT("没有该家园的访问权。"));
    UWorld* Target = Host->Open(Planet);
    const int32 Port = Target ? FGHGalaxyHost::ListeningPort(*Target) : 0;
    const auto* State = Target ? Target->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!Port || !State || !State->Planet().Terrain() || State->GetChart().Generation.PlanetId != Planet)
        return ClientRefused(INVTEXT("目标星球未就绪，请检查地图和监听端口"));
    // 空服场景重开时会重新构建碰撞与站点，不能用上次装载的错误永久封锁该星。
    if (State->Planet().Scene() && !State->Planet().Error().IsEmpty()) return ClientRefused(State->Planet().Error());
    if (const auto Error = Slot->CheckArrival(*Target, Planet, PC->Inventory->GetSnapshot(), PC->Session->State());
        !Error.IsEmpty()) return ClientRefused(FText::FromString(Error));
    // 发布换星许可前结束来源会话。复用离线快照冻结库存与任务，抵达前 Current 仍指向来源星。
    if (!Mode->Leave(*PC)) return PC->RejectLanding(INVTEXT("角色存档失败，已取消出航。"));
    Slot->Flight = {FGuid::NewGuid(), Planet, FPlatformTime::Seconds() + 60.};
    PC->UnPossess();
    Pawn->Destroy();
    FTimerHandle DepartureTimeout;
    GetWorld()->GetTimerManager().SetTimer(DepartureTimeout, PC, &AGHInventoryPlayerController::Disconnect, 60.f, false);
    // 航班编号只用于关联这次跳转，身份凭据仍由目标控制器的登录 RPC 单独提交。
    PC->ClientTravel(FString::Printf(TEXT("127.0.0.1:%d?GHFlight=%s"), Port,
        *Slot->Flight.Id.ToString(EGuidFormats::Digits)), TRAVEL_Absolute);
}
