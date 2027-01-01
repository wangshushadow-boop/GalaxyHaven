#include "Coop/GHCoopComponent.h"
#include "Coop/GHCoopRuntime.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"

namespace GH::Coop
{
    static const FGHPlayerSlot* Identify(const FGHGalaxyHost& Host, const AGHInventoryPlayerController& PC, FContext& C)
    {
        const auto* Game = PC.GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Slot = Host.ActiveSlot(PC, Game);
        if (!Slot) return nullptr;
        const int32 Id = PC.AuthenticatedSlot();
        const auto& Names = Host.Homes.Names;
        C.Me = Names[Id];
        if (Names.Num() == 2) C.Peer = Names[1 - Id];
        C.Planet = Slot->Current;
        C.bHub = Game->Planet().Role() == EGHPlanetRole::Hub;
        C.bFrontier = C.bHub && Game->GetChart().HasFrontier();
        C.bResource = Game->Planet().Role() == EGHPlanetRole::Resource;
        return C.bHub || C.bResource ? Slot : nullptr;
    }

    static FString Apply(EGHCoopTopic Topic, FGHCoopState& S, const FContext& C, FEffect& Effect)
    {
        switch (Topic)
        {
        case EGHCoopTopic::Expedition: return ApplyExpedition(S.Expedition, C, Effect);
        case EGHCoopTopic::Guild: return ApplyGuild(S.Guild, C, Effect);
        case EGHCoopTopic::Frontier: return ApplyFrontier(S.Frontier, C, Effect);
        default: return TEXT("未知协作请求。");
        }
    }

    static FGHCoopState SnapshotFor(EGHCoopTopic Topic, const FGHCoopState& Live, const FContext& C)
    {
        FGHCoopState Snapshot;
        Snapshot.Revision = Live.PublicRevision(Topic);
        switch (Topic)
        {
        case EGHCoopTopic::Expedition:
            Snapshot.Expedition = Live.Expedition;
            FilterExpedition(Snapshot.Expedition, C.Me);
            break;
        case EGHCoopTopic::Guild:
            Snapshot.Guild = GuildView(Live.Guild, C.Me, C.Peer);
            break;
        case EGHCoopTopic::Frontier:
            Snapshot.Frontier = Live.Frontier;
            FilterFrontier(Snapshot.Frontier, C.Me);
            break;
        }
        return Snapshot;
    }

    static const AGHInventoryPlayerController* RescueController(const FGHActorAuthority& Player)
    {
        const auto* Pawn = Player.Player();
        const auto* PC = Pawn ? Cast<AGHInventoryPlayerController>(Pawn->GetController()) : nullptr;
        return PC && PC->GetPawn() == Pawn && PC->GetNetMode() == NM_DedicatedServer ? PC : nullptr;
    }

    int64 ActiveEvent(const FGHActorAuthority& Player)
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

void UGHCoopComponent::ResetClientRequests()
{
    Pending.Reset();
    View = {};
    Me.Reset();
    Peer.Reset();
    Feedback = {};
    ClockOffset = 0.;
    bStale = false;
    ++Serial;
}

void UGHCoopComponent::Request(const FGHCoopIntent& Intent)
{
    if (GetNetMode() != NM_Client || IsWaiting()) return;
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    // 写请求保留原操作者和按钮版本。切页和刷新只读，不受资产变化影响。
    if (!PC || (Intent.Action && (bStale || Current != Intent.Topic || View.Revision != Intent.Revision ||
        PC->AssetVersion() != Intent.Assets))) return;
    const auto Viewer = Intent.Action ? Pending.Actor : FGHActorIntent::From(PC);
    if (!Viewer.Resolve(PC)) return;
    if (Viewer != Pending.Actor) ResetClientRequests();
    ServerRequest(Viewer, Pending.Begin(Viewer), Intent);
}

int64 UGHCoopComponent::Now() const
{
    return int64(ClockOffset + FPlatformTime::Seconds());
}

void UGHCoopComponent::ClientChanged_Implementation(EGHCoopTopic Topic, int64 Revision)
{
    if (Topic == Current && Revision > View.Revision && Pending.Actor.Resolve(GetOwner())) bStale = true;
}

void UGHCoopComponent::ClientResult_Implementation(const FGHActorIntent& Actor, uint32 RequestId, EGHCoopTopic Topic, const FGHCoopState& Snapshot,
    const FString& Name, const FString& Partner, int64 ServerTime, const FText& Message)
{
    if (!Pending.Accept(Actor, RequestId, GetOwner())) return;
    Current = Topic;
    View = Snapshot;
    Me = Name;
    Peer = Partner;
    Feedback = Message;
    ClockOffset = double(ServerTime) - FPlatformTime::Seconds();
    bStale = false;
    ++Serial;
}

void UGHCoopComponent::ServerRequest_Implementation(const FGHActorIntent& Actor, uint32 RequestId, const FGHCoopIntent& Intent)
{
    using namespace GH::Coop;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || GetNetMode() != NM_DedicatedServer) return;
    const FGHActorAuthority Authority(Actor, *PC->Session);
    const auto Topic = Intent.Topic;
    FContext C;
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    const auto* Slot = Host ? Identify(*Host, *PC, C) : nullptr;
    const auto Failure = [&](const FText& Message)
    {
        if (Authority.BoundSession()) ClientResult(Actor, RequestId, Topic, {}, {}, {}, 0, Message);
    };
    if (!Slot || !PC->AtService(Authority))
        return Failure(INVTEXT("请在主星或资源星服务站重新连接。"));

    const auto& Log = PC->Session->State();
    C.bShip = Log.Ship.bOwned;
    auto* Live = Synchronize(*Host, Topic, C);
    const int32 Id = PC->AuthenticatedSlot();
    if (!Live) return Failure(INVTEXT("协作进度暂时无法读取或保存，请稍后刷新。"));
    auto Reply = [&](FText Message)
    {
        if (!Authority.BoundSession()) return;
        auto Snapshot = SnapshotFor(Topic, *Live, C);
        if (Topic == EGHCoopTopic::Guild && Snapshot.Guild.Find(C.Me))
        {
            const int32 Page = !Intent.Action && Intent.Revision == Live->Revision ? Intent.Quantity : 0;
            if (!ReadGuildLedger.IsBound() || !ReadGuildLedger.Execute(Host->Seed, Id, Page, Snapshot.Guild))
                Message = FText::Format(INVTEXT("{0} 公会账目读取失败，请刷新。"), Message);
        }
        if (Authority.BoundSession()) ClientResult(Actor, RequestId, Topic, Snapshot, C.Me, C.Peer, C.Now, Message);
    };

    if (!Intent.Action) return Reply(FText::GetEmpty());
    if (Intent.Action == uint8(EExpedition::Defeat) || Intent.Revision != Live->PublicRevision(Topic) ||
        !PC->CanCommitService(Authority, Intent.Assets))
        return Reply(INVTEXT("状态已变化或当前无法交互，请核对后重试。"));

    auto Next = *Live;
    C.Action = Intent.Action;
    C.Material = Intent.Material;
    C.Quantity = Intent.Quantity;
    FEffect Effect;
    if (const auto Error = Apply(Topic, Next, C, Effect); !Error.IsEmpty()) return Reply(FText::FromString(Error));

    TOptional<FGHCharacterRecord> Assets;
    if (Effect.ChangesAssets())
    {
        const auto& Inventory = *PC->Inventory;
        auto& Record = Assets.Emplace(Slot->Capture(*PC->Session, Inventory.GetSnapshot(), Inventory.Ammunition(), Log));
        int64 Balance = 0;
        const auto Result = Log.CanAdvance() ?
            Log.PlanSettlement(Record.Bag, Effect.Coins, Effect.Materials, Balance) : EGHResult::JournalLimit;
        if (Result == EGHResult::JournalLimit || Result == EGHResult::Funds) return Reply(INVTEXT("余额不足或超过上限。"));
        if (Result != EGHResult::Success) return Reply(INVTEXT("请检查材料、背包容量和交付预留。"));
        Record.Journal.SettleBalance(Balance, Record.Journal.Wallet.PlayedMs);
    }
    if (!Commit(*Host, Topic, *Live, Next, Id, C, Effect, Assets ? &Assets.GetValue() : nullptr))
        return Reply(INVTEXT("保存失败，未结算，请重试。"));
    if (!Authority.BoundSession()) return;
    if (Assets) PC->PublishSettlement(MoveTemp(*Assets));
    Reply(INVTEXT("操作已完成。"));
}
