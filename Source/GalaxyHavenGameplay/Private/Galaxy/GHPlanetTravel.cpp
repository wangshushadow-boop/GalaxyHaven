#include "Galaxy/GHPlanetTravel.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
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
    const auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    if (!Slot || Slot->Online.Get() != PC || !PC->Session->IsBound() || !Pawn || Pawn->Health() <= 0 ||
        !Pawn->Actions().Allows(EGHMotion::Interact) || !GH::Players::IsLoopback(PC->GetNetConnection()))
        return ClientRefused(INVTEXT("当前无法离开星球"));
    if (FPlatformTime::Seconds() < Slot->Deadline) return ClientRefused(INVTEXT("正在换星，请稍候"));
    UWorld* Target = Host->Open(Planet);
    const int32 Port = Target ? FGHGalaxyHost::ListeningPort(*Target) : 0;
    if (!Port)
        return ClientRefused(INVTEXT("目标星球未就绪，请检查地图和监听端口"));
    if (const auto Error = Slot->CheckArrival(*Target, Planet, PC->Inventory->GetSnapshot(), PC->Session->State());
        !Error.IsEmpty()) return ClientRefused(FText::FromString(Error));
    Slot->Destination = Planet;
    Slot->Deadline = FPlatformTime::Seconds() + 60.;
    // 与本机登录策略一致。目的地由专服确定，票据仅经目标控制器的登录 RPC 发送。
    PC->ClientTravel(FString::Printf(TEXT("127.0.0.1:%d"), Port), TRAVEL_Absolute);
}
