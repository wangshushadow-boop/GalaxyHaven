#pragma once

#include <gametools/crafting/recipe.hpp>
#include <gametools/resource/harvest.hpp>
#include <initializer_list>

namespace GH::Farm
{
    constexpr int MaxOffline = 300;
    constexpr int BuildCost = 2;
    struct FCycle { int Seconds, Input, Output; };
    struct FStock { int& Seeds; int& Grain; int& Eggs; int Limit; };

    inline bool Valid(const auto& Job, std::int64_t ChangedAt)
    {
        if (Job.Settled < 0 || (!Job.bBuilt && Job.Settled)) return false;
        if (!Job.Due) return !Job.bReady && !Job.Input && !Job.Output;
        return Job.bBuilt && Job.Settled < INT64_MAX && Job.Input > 0 && Job.Output > 0 &&
            Job.Due > 0 && Job.Due <= ChangedAt + MaxOffline && Job.bReady == (Job.Due <= ChangedAt);
    }

    inline bool Begin(auto& Job, FCycle Cycle, int& Input, int Room, std::int64_t Now, const auto& Note)
    {
        if (!Job.bBuilt || Job.Due || Job.Settled == INT64_MAX || Cycle.Seconds < 1 || Cycle.Seconds > MaxOffline)
            return false;
        int Cost;
        using namespace gametools::crafting;
        if (quote_batches({&Cycle.Input, 1}, {&Input, 1}, 1, Cycle.Output, Room, {&Cost, 1}).status != RecipeStatus::Success)
            return false;
        Input -= Cost;
        Job.Input = Cost;
        Job.Output = Cycle.Output;
        Job.Due = Now + Cycle.Seconds;
        Note(Job, Now, Cost, 0);
        return true;
    }

    inline bool Collect(auto& Job, int& Product, int Limit, std::int64_t Now, const auto& Note)
    {
        if (!Job.bReady) return false;
        using namespace gametools::resource;
        const auto Plan = plan_harvest(1, 1, Job.Output, Limit - Product);
        if (Plan.status != HarvestStatus::Success) return false;
        Product += Plan.produced;
        Note(Job, Now, 0, Plan.produced);
        ++Job.Settled;
        Job.Input = Job.Output = 0;
        Job.Due = 0;
        Job.bReady = false;
        return true;
    }

    inline std::int64_t NextDue(const auto& Farm)
    {
        // 回拨时的存取在上次结算时刻生效，早于任何尚未成熟的批次。
        if (Farm.bResumePending) return Farm.ChangedAt;
        std::int64_t Next = 0;
        for (const auto* Job : {&Farm.Field, &Farm.Pen})
            if (!Job->bReady && Job->Due && (!Next || Job->Due < Next)) Next = Job->Due;
        return Next;
    }

    // 缺料或满仓时也要记录库存的时间边界，不能越过尚未处理的事件。
    inline void Checkpoint(auto& Farm, std::int64_t Now, int Limit)
    {
        const auto Next = NextDue(Farm);
        if (Limit <= 0 || Now <= 0 || Now > INT64_MAX - MaxOffline || (Next && Next <= Now)) return;
        Farm.MaterialLimit = Limit;
        if (Now < Farm.ChangedAt) Farm.bResumePending = Farm.bHired;
        else Farm.ChangedAt = Now;
    }

    // 没有活动工单时只从当前时间重新开工，不补发缺料、满仓或未雇工期间的产量。
    inline bool Advance(auto& Farm, FStock Stock, FCycle Crop, FCycle Feed, std::int64_t Now, const auto& Note)
    {
        if (Now < Farm.ChangedAt || Now <= 0 || Now > INT64_MAX - MaxOffline) return false;
        auto& Field = Farm.Field;
        auto& Pen = Farm.Pen;
        // 旧时间段不能用扩容后才有的空间。缩容时也不能让实际存量超过现上限。
        const int CurrentLimit = Stock.Limit;
        if (Farm.MaterialLimit < CurrentLimit) Stock.Limit = Farm.MaterialLimit;
        Farm.MaterialLimit = CurrentLimit;
        bool Changed = false;
        const auto Work = [&](std::int64_t At)
        {
            if (!Farm.bHired) return;
            Changed |= Collect(Pen, Stock.Eggs, Stock.Limit, At, Note);
            // 先尝试腾出谷仓，若原先缺料，收获后可以在同一时刻投喂。
            const auto Harvest = [&]{ Changed |= Collect(Field, Stock.Grain, Stock.Limit, At, Note); };
            const bool HasFeed = Stock.Grain >= Feed.Input;
            if (!HasFeed) Harvest();
            Changed |= Begin(Pen, Feed, Stock.Grain, Stock.Limit - Stock.Eggs, At, Note);
            if (HasFeed) Harvest();
            Changed |= Begin(Field, Crop, Stock.Seeds, Stock.Limit - Stock.Grain, At, Note);
        };

        // 按原到期时间记账。超额离线时段只推迟尚未完成的批次，不改历史流水。
        const auto End = Farm.bHired && Now - Farm.ChangedAt > MaxOffline ? Farm.ChangedAt + MaxOffline : Now;
        for (;;)
        {
            const auto Next = NextDue(Farm);
            if (!Next || Next > End) break;
            // 多次存取只按最终库存尝试一次，即使仍缺料也消费该事件。
            Farm.bResumePending = false;
            for (auto* Job : {&Field, &Pen})
                if (!Job->bReady && Job->Due == Next) Job->bReady = Changed = true;
            if (Next == Now) break;
            Work(Next);
        }
        if (End < Now)
            for (auto* Job : {&Field, &Pen})
                if (Job->Due && !Job->bReady) Job->Due += Now - End;
        Stock.Limit = CurrentLimit;
        Work(Now);
        if (Changed) Farm.ChangedAt = Now;
        return Changed;
    }

    inline bool Recover(const auto& Job, int& Input, int& Product)
    {
        if (!Job.Due) return true;
        int& Stored = Job.bReady ? Product : Input;
        const int Count = Job.bReady ? Job.Output : Job.Input;
        if (Count > INT32_MAX - Stored) return false;
        Stored += Count;
        return true;
    }
}
