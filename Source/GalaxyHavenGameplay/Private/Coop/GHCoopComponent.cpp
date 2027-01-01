#include "Coop/GHCoopComponent.h"
#include "Coop/GHCoopRuntime.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"

namespace GH::Coop
{
    static const AGHInventoryPlayerController* RescueController(const FGHCombatSource& Player)
    {
        const auto* Pawn = Player.Recipient();
        const auto* PC = Pawn ? Cast<AGHInventoryPlayerController>(Pawn->GetController()) : nullptr;
        return PC && PC->GetPawn() == Pawn && PC->GetNetMode() == NM_DedicatedServer ? PC : nullptr;
    }

    int64 ActiveEvent(const FGHCombatSource& Player)
    {
        const auto* PC = RescueController(Player);
        if (!PC) return 0;
        auto* Host = FGHGalaxyHost::For(*PC->GetWorld());
        FContext C;
        if (!Host || !Identify(*Host, *PC, C) || !C.bResource) return 0;
        const auto* Live = ReadCurrent(*Host, EGHCoopTopic::Expedition, C);
        return Live ? ActiveExpedition(Live->Expedition, C) : 0;
    }

    void CreditDefeat(const UWorld& World, TConstArrayView<FRescueHit> Hits)
    {
        // 同一次击败只取一次结算时间，所有合格席位一起提交。失败时保留待补写的席位。
        auto* Host = FGHGalaxyHost::For(World);
        FContext C;
        auto* Live = Host ? ReadCurrent(*Host, EGHCoopTopic::Expedition, C) : nullptr;
        if (!Live) return;
        for (const auto& Hit : Hits)
        {
            const auto* PC = RescueController(Hit.Player);
            if (PC && PC->GetWorld() == &World && Identify(*Host, *PC, C))
                Live->PendingRescue.Add(Live->Expedition, C, Hit.EventId);
        }
        if (!FlushRescue(*Host, *Live, C.Now))
            UE_LOG(LogTemp, Warning, TEXT("救援贡献等待补写 event=%lld"), Live->Expedition.EventId);
    }
}

UGHCoopComponent::UGHCoopComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHCoopComponent::Request(const FGHCoopIntent& Intent)
{
    if (GetNetMode() != NM_Client || IsWaiting()) return;
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    // 写请求保留原操作者和按钮版本。切页和刷新只读，不受资产变化影响。
    if (!PC || (Intent.Action && (bStale || Current != Intent.Topic || View.Revision != Intent.Revision ||
        PC->AssetVersion() != Intent.Assets))) return;
    if (!Intent.Action) Pending.Actor = FGHActorIntent::From(PC);
    if (!Pending.Begin(Pending.Actor, PC)) return;
    ServerRequest(Pending.Actor, Intent);
}

int64 UGHCoopComponent::Now() const
{
    return int64(ClockOffset + FPlatformTime::Seconds());
}

void UGHCoopComponent::ClientChanged_Implementation(EGHCoopTopic Topic, int64 Revision)
{
    if (Topic == Current && Revision > View.Revision) bStale = true;
}

void UGHCoopComponent::ClientResult_Implementation(const FGHActorIntent& Actor, EGHCoopTopic Topic, const FGHCoopState& Snapshot,
    const FString& Name, const FString& Partner, int64 ServerTime, const FText& Message)
{
    if (!Pending.Accepts(Actor, GetOwner())) return;
    Current = Topic;
    View = Snapshot;
    Me = Name;
    Peer = Partner;
    Feedback = Message;
    ClockOffset = double(ServerTime) - FPlatformTime::Seconds();
    Pending.Finish();
    bStale = false;
    ++Serial;
}

UGHCoopComponent::FAuthority UGHCoopComponent::Authority;

void UGHCoopComponent::ServerRequest_Implementation(const FGHActorIntent& Actor, const FGHCoopIntent& Intent)
{
    if (GetNetMode() != NM_DedicatedServer) return;
    if (!Authority.IsBound())
        return ClientResult(Actor, Intent.Topic, {}, {}, {}, 0, INVTEXT("协作服务未就绪。"));
    Authority.Execute(*this, Actor, Intent);
}
