#include "Galaxy/GHPlanetTravel.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"

bool FGHGalaxyHost::PrepareGateTarget(int32 Id, const FString& Planet)
{
    if (!GetDefault<UGHPlanetCatalog>()->IsFreightStop(Planet) || !CanEnter(Id, Planet)) return false;
    auto* World = Open(Planet);
    if (!World) return false;
    // 空服按需安装地表，只准备常驻站点。已有场景须通过与降落相同的站点检查。
    const auto& Destination = World->GetGameState<AGHGalaxyGameState>()->Planet();
    return Destination.Error().IsEmpty() &&
        (Destination.Scene() ? AGHFieldStation::Ready(*World) : AGHFieldStation::Prepare(*World));
}

void UGHPlanetTravel::Port(EGHPortAction Action, const FString& Target, int32 Material, int32 Quantity)
{
    if (GetNetMode() != NM_Client || IsBoarding()) return;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* Homes = PC ? PC->FindComponentByClass<UGHHomeComponent>() : nullptr;
    if (!Game || !Homes) return;
    const auto* Site = Homes->Find(Game->GetChart().Generation.PlanetId);
    Pending.Hold(FGHActorIntent::From(PC));
    if (!IsBoarding()) return;
    ReadyAt = 0.;
    Feedback = {};
    ServerPort(Pending.Actor, Action, Target, Material, Quantity, PC->AssetVersion(), Site ? Site->Revision : 0);
}

UGHPlanetTravel::FPortAuthority UGHPlanetTravel::PortAuthority;

void UGHPlanetTravel::ServerPort_Implementation(const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, const FGHAssetVersion& Assets, int64 Deed)
{
    if (GetNetMode() != NM_DedicatedServer) return;
    if (IsBoarding() || !Intent.Resolve(GetOwner())) return;
    if (!PortAuthority.IsBound()) return ClientResult(Intent, INVTEXT("星港服务未就绪。"));
    if (Action != EGHPortAction::BuildGate)
        return PortAuthority.Execute(*this, Intent, Action, Target, Material, Quantity, Assets, Deed);

    // 建门可能新开世界。离开网络分发后再校验连接、位置和各项版本，不跨帧持有候选数据。
    Pending.Hold(Intent);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Intent, Target, Assets, Deed](float)
        {
            if (Pending.Actor != Intent || !IsBoarding()) return false;
            Pending.Clear();
            if (PortAuthority.IsBound())
                PortAuthority.Execute(*this, Intent, EGHPortAction::BuildGate, Target, INDEX_NONE, 0, Assets, Deed);
            else ClientResult(Intent, INVTEXT("星港服务未就绪。"));
            return false;
        }));
}
