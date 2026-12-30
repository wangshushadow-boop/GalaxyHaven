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

    inline bool Begin(auto& Job, FCycle Cycle, int& Input, int Room, std::int64_t Now)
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
        return true;
    }

    inline bool Collect(auto& Job, int& Product, int Limit)
    {
        if (!Job.bReady) return false;
        using namespace gametools::resource;
        const auto Plan = plan_harvest(1, 1, Job.Output, Limit - Product);
        if (Plan.status != HarvestStatus::Success) return false;
        Product += Plan.produced;
        ++Job.Settled;
        Job.Input = Job.Output = 0;
        Job.Due = 0;
        Job.bReady = false;
        return true;
    }

    inline std::int64_t NextDue(const auto& Farm)
    {
        std::int64_t Next = 0;
        for (const auto* Job : {&Farm.Field, &Farm.Pen})
            if (!Job->bReady && Job->Due && (!Next || Job->Due < Next)) Next = Job->Due;
        return Next;
    }

    // 离线额度从最后一次在线存档算起。尚未处理的到期事件不能借存档移动起算点。
    inline void Checkpoint(auto& Farm, std::int64_t Now)
    {
        if (Farm.bHired && Now > Farm.ChangedAt && Now <= INT64_MAX - MaxOffline && NextDue(Farm) > Now)
            Farm.ChangedAt = Now;
    }

    // 没有活动工单时只从当前时间重新开工，不补发缺料、满仓或未雇工期间的产量。
    inline bool Advance(auto& Farm, FStock Stock, FCycle Crop, FCycle Feed, std::int64_t Now)
    {
        if (Now < Farm.ChangedAt || Now <= 0 || Now > INT64_MAX - MaxOffline) return false;
        auto& Field = Farm.Field;
        auto& Pen = Farm.Pen;
        bool Changed = false;
        const auto Work = [&](std::int64_t At)
        {
            if (!Farm.bHired) return;
            Changed |= Collect(Pen, Stock.Eggs, Stock.Limit);
            // 先尝试腾出谷仓，若原先缺料，收获后可以在同一时刻投喂。
            const auto Harvest = [&]{ Changed |= Collect(Field, Stock.Grain, Stock.Limit); };
            const bool HasFeed = Stock.Grain >= Feed.Input;
            if (!HasFeed) Harvest();
            Changed |= Begin(Pen, Feed, Stock.Grain, Stock.Limit - Stock.Eggs, At);
            if (HasFeed) Harvest();
            Changed |= Begin(Field, Crop, Stock.Seeds, Stock.Limit - Stock.Grain, At);
        };

        // 丢弃超出离线额度的时间，保留两条生产线的相对顺序和未满一批的进度。
        const auto Skip = Now - Farm.ChangedAt - MaxOffline;
        if (Farm.bHired && Skip > 0)
            for (auto* Job : {&Field, &Pen})
                if (Job->Due && !Job->bReady) Job->Due += Skip;

        for (;;)
        {
            const auto Next = NextDue(Farm);
            const auto At = Next && Next < Now ? Next : Now;
            for (auto* Job : {&Field, &Pen})
                if (!Job->bReady && Job->Due == At) Job->bReady = Changed = true;
            Work(At);
            if (At == Now) break;
        }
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
