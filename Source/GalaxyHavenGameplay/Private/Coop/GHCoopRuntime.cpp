#include "Coop/GHCoopRuntime.h"
#include "Galaxy/GHGalaxyHost.h"

namespace GH::Coop
{
    FRead Read;
    FWrite Write;

    FGHCoopState* Load(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C)
    {
        if (!Read.IsBound() || !Write.IsBound() || Topic > EGHCoopTopic::Frontier) return nullptr;
        auto* State = Host.Coop.Find(Topic);
        if (!State)
        {
            FGHCoopState Saved;
            if (!Read.Execute(Host.Seed, Topic, Saved)) return nullptr;
            Saved.StartClock(FDateTime::UtcNow().ToUnixTimestamp(), FPlatformTime::Seconds());
            State = &Host.Coop.Add(Topic, MoveTemp(Saved));
        }
        C.Now = State->TimeAt(FPlatformTime::Seconds());
        return State;
    }

    bool Commit(FGHGalaxyHost& Host, EGHCoopTopic Topic, FGHCoopState& Live, FGHCoopState& Next,
        int32 Id, const FContext& C, const FEffect& Effect, FGHCharacterRecord* Record)
    {
        if (Live.Revision == MAX_int64 || Next.Revision != Live.Revision) return false;
        ++Next.Revision;
        Next.Updated = C.Now;
        if (!Write.Execute(Host.Seed, Topic, Next, Id, C, Effect, Record)) return false;
        Next.Guild.Pending.Reset();
        Live = MoveTemp(Next);
        // 密令只回给提交者，直至本轮结束。其他操作只通知版本变化。
        if (Live.PublicRevision(Topic) != Live.Revision) return true;
        if (Topic == EGHCoopTopic::Frontier) PublishFrontier(Host, &Live.Frontier);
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

    static bool Advance(EGHCoopTopic Topic, FGHCoopState& S, int64 Now)
    {
        switch (Topic)
        {
        case EGHCoopTopic::Expedition: return AdvanceExpedition(S.Expedition, Now);
        case EGHCoopTopic::Guild: return AdvanceGuild(S.Guild, Now);
        case EGHCoopTopic::Frontier: return AdvanceFrontier(S.Frontier, Now);
        default: return false;
        }
    }

    FGHCoopState* Synchronize(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C)
    {
        const bool bPublish = Topic == EGHCoopTopic::Frontier && !Host.Coop.Contains(Topic);
        auto* Live = Load(Host, Topic, C);
        if (!Live) return nullptr;
        if (Topic == EGHCoopTopic::Expedition && !FlushRescue(Host, *Live, C.Now)) return nullptr;

        // 同一条路径处理空服到期和操作前补算。系统结算没有角色，不借用发起查询的玩家身份。
        auto Next = *Live;
        if (Advance(Topic, Next, C.Now))
        {
            Next.PendingRescue = {};
            FContext System;
            System.Now = C.Now;
            if (!Commit(Host, Topic, *Live, Next, INDEX_NONE, System))
            {
                if (Topic == EGHCoopTopic::Frontier) PublishFrontier(Host, nullptr);
                return nullptr;
            }
        }
        else if (bPublish) PublishFrontier(Host, &Live->Frontier);
        return Live;
    }
}

void FGHGalaxyHost::AdvanceCoop()
{
    for (auto Topic : {EGHCoopTopic::Expedition, EGHCoopTopic::Guild, EGHCoopTopic::Frontier})
    {
        GH::Coop::FContext C;
        GH::Coop::Synchronize(*this, Topic, C);
    }
}
