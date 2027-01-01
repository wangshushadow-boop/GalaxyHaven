#include "Economy/GHCommerce.h"
#include "Galaxy/GHServerTime.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Home/GHHome.h"
#include "Players/GHCharacterRecord.h"

GH::Commerce::FRead GH::Commerce::Read;
GH::Commerce::FTrade GH::Commerce::Trade;

UGHCommerceComponent::UGHCommerceComponent()
{
    SetIsReplicatedByDefault(true);
}

int64 UGHCommerceComponent::Now() const
{
    return ClockOffset ? int64(ClockOffset + FPlatformTime::Seconds()) : GH::Time::Now();
}

void UGHCommerceComponent::Request(FGHCommerceRequest Intent)
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || GetNetMode() != NM_Client || IsWaiting()) return;
    // 只有刷新可以更换面板的操作者，旧报价不能转给重控或复活后的角色。
    if (Intent.Action == EGHCommerceAction::Refresh) Pending.Actor = FGHActorIntent::From(PC);
    if (!Pending.Begin(Pending.Actor, PC)) return;
    Intent.Assets = PC->AssetVersion();
    ServerRequest(Pending.Actor, Intent);
}

void UGHCommerceComponent::ClientResult_Implementation(const FGHActorIntent& Actor, const TArray<FGHMarketEntry>& Rows,
    const FGHFarmTerms& Terms, const FText& Message, int64 ServerTime)
{
    if (!Pending.Accepts(Actor, GetOwner())) return;
    ClockOffset = double(ServerTime) - FPlatformTime::Seconds();
    Entries = Rows;
    FarmTerms = Terms;
    Feedback = Message;
    Pending.Finish();
    ++Revision;
}

UGHCommerceComponent::FAuthority UGHCommerceComponent::Authority;

void UGHCommerceComponent::ServerRequest_Implementation(const FGHActorIntent& Actor, const FGHCommerceRequest& Intent)
{
    if (GetNetMode() != NM_DedicatedServer) return;
    if (!Authority.IsBound())
        return ClientResult(Actor, {}, {}, INVTEXT("市场服务未就绪。"), GH::Time::Now());
    Authority.Execute(*this, Actor, Intent);
}
