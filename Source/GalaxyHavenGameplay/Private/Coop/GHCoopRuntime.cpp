#include "Coop/GHCoopRuntime.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHInventoryGameMode.h"

void FGHCoopState::StartClock(const GH::Time::FBootClock& Clock, int64 Utc)
{
    if (Revision && Boot.IsValid() && Boot == Clock.Boot && TimeAt(Clock.Millis) >= Updated) return;

    // 机器重启或无法核实启动标识时，不能用系统时间推断输赢。
    bInterrupted = Expedition.Deadline || Frontier.Until;
    Boot = Clock.Boot;
    OriginMs = FMath::Max(Utc, Updated) * 1000 - Clock.Millis;
}

int64 FGHCoopState::ServerTime() const
{
    if (!GH::Time::Clock.IsBound()) return 0;
    const auto Tick = GH::Time::Clock.Execute();
    if (Tick.Millis < 0 || Tick.Boot != Boot) return 0;
    const int64 Now = TimeAt(Tick.Millis);
    return Now >= Updated ? Now : 0;
}

bool FGHCoopState::Advance(EGHCoopTopic Topic, int64 Now)
{
    using namespace GH::Coop;
    switch (Topic)
    {
    case EGHCoopTopic::Expedition:
        return AdvanceExpedition(Expedition, bInterrupted ? Expedition.Deadline : Now);
    case EGHCoopTopic::Guild:
        return AdvanceGuild(Guild, Now);
    case EGHCoopTopic::Frontier:
        if (!bInterrupted) return AdvanceFrontier(Frontier, Now);
        InterruptFrontier(Frontier, Updated, Now);
        return true;
    default: return false;
    }
}

namespace GH::Coop
{
    FRead Read;
    FWrite Write;

    static FGHCoopState* Load(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C)
    {
        if (!Read.IsBound() || !Write.IsBound() || !GH::Time::Clock.IsBound() || Topic > EGHCoopTopic::Frontier) return nullptr;
        if (auto* State = Host.Coop.Find(Topic))
        {
            C.Now = State->ServerTime();
            return C.Now > 0 ? State : nullptr;
        }
        FGHCoopState Saved;
        if (!Read.Execute(Host.Seed, Topic, Saved)) return nullptr;
        const auto Tick = GH::Time::Clock.Execute();
        if (Tick.Millis < 0) return nullptr;
        Saved.StartClock(Tick, FDateTime::UtcNow().ToUnixTimestamp());
        C.Now = Saved.TimeAt(Tick.Millis);
        return C.Now > 0 ? &Host.Coop.Add(Topic, MoveTemp(Saved)) : nullptr;
    }

    bool Commit(FGHGalaxyHost& Host, EGHCoopTopic Topic, FGHCoopState& Live, FGHCoopState& Next,
        int32 Id, const FContext& C, const FEffect& Effect, FGHCharacterRecord* Record)
    {
        if (Live.Revision == MAX_int64 || Next.Revision != Live.Revision) return false;
        ++Next.Revision;
        Next.Updated = C.Now;
        if (!Write.Execute(Host.Seed, Topic, Next, Id, C, Effect, Record)) return false;
        Next.bInterrupted = false;
        Next.Guild.Pending.Reset();
        const bool bPublish = Topic == EGHCoopTopic::Frontier &&
            (!Host.bFrontierPublished || !Live.Frontier.SameChartAs(Next.Frontier));
        Live = MoveTemp(Next);
        // 密令只回给提交者，直至本轮结束。其他操作只通知版本变化。
        if (Live.PublicRevision(Topic) != Live.Revision) return true;
        if (bPublish) PublishFrontier(Host, &Live.Frontier);
        for (const auto& Pair : Host.Players)
            if (auto* Other = Pair.Value.Online.Get())
                if (auto* Panel = Other->FindComponentByClass<UGHCoopComponent>())
                    Panel->ClientChanged(Topic, Live.Revision);
        return true;
    }

    bool FlushRescue(FGHGalaxyHost& Host, FGHCoopState& Live, int64 Now)
    {
        if (!Live.PendingRescue.Seats || Now >= Live.Expedition.Deadline) return true;
        auto Next = Live;
        if (!Live.PendingRescue.Apply(Next.Expedition, Now))
        {
            Live.PendingRescue = {};
            return true;
        }
        Next.PendingRescue = {};
        FContext C;
        C.Action = uint8(EExpedition::Defeat);
        C.Now = Now;
        return Commit(Host, EGHCoopTopic::Expedition, Live, Next, INDEX_NONE, C);
    }

    static bool NeedsAdvance(const FGHCoopState& State, EGHCoopTopic Topic, int64 Now)
    {
        if (Topic == EGHCoopTopic::Guild) return State.Guild.HasArrivals(Now);
        const int64 Deadline = Topic == EGHCoopTopic::Expedition ? State.Expedition.Deadline : State.Frontier.Until;
        return State.bInterrupted || (Deadline && Now >= Deadline);
    }

    FGHCoopState* ReadCurrent(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C)
    {
        auto* Live = Load(Host, Topic, C);
        // 空服定时器和操作前补算共用预检，只在到期或中断时复制状态。
        if (Live && NeedsAdvance(*Live, Topic, C.Now))
        {
            auto Next = *Live;
            if (Next.Advance(Topic, C.Now))
            {
                Next.PendingRescue = {};
                FContext System;
                System.Now = C.Now;
                if (Commit(Host, Topic, *Live, Next, INDEX_NONE, System)) return Live;
                Live = nullptr;
            }
        }
        // 正常变更由 Commit 发布。只读路径只负责首次上线、故障撤下和恢复。
        if (Topic == EGHCoopTopic::Frontier && Host.bFrontierPublished != (Live != nullptr))
            PublishFrontier(Host, Live ? &Live->Frontier : nullptr);
        return Live;
    }

    FGHCoopState* Synchronize(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C)
    {
        auto* Live = ReadCurrent(Host, Topic, C);
        if (Live && Topic == EGHCoopTopic::Expedition && !FlushRescue(Host, *Live, C.Now)) return nullptr;
        return Live;
    }
}

const FGHPlayerSlot* GH::Coop::Identify(const FGHGalaxyHost& Host, const AGHInventoryPlayerController& PC, FContext& C)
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

FString GH::Coop::Apply(EGHCoopTopic Topic, FGHCoopState& S, const FContext& C, FEffect& Effect)
{
    switch (Topic)
    {
    case EGHCoopTopic::Expedition: return ApplyExpedition(S.Expedition, C, Effect);
    case EGHCoopTopic::Guild: return ApplyGuild(S.Guild, C, Effect);
    case EGHCoopTopic::Frontier: return ApplyFrontier(S.Frontier, C, Effect);
    default: return TEXT("未知协作请求。");
    }
}

FGHCoopState GH::Coop::SnapshotFor(EGHCoopTopic Topic, const FGHCoopState& Live, const FContext& C)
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

void FGHGalaxyHost::AdvanceCoop()
{
    for (auto Topic : {EGHCoopTopic::Expedition, EGHCoopTopic::Guild, EGHCoopTopic::Frontier})
    {
        GH::Coop::FContext C;
        GH::Coop::Synchronize(*this, Topic, C);
    }
}
