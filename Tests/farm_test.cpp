#include "Production/GHFarmRules.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace GH::Farm;

namespace
{
    struct Batch
    {
        bool bBuilt = true, bReady = false;
        std::int64_t Due = 0, Settled = 0;
        int Input = 0, Output = 0;
        bool operator==(const Batch&) const = default;
    };

    constexpr FCycle Crop{30, 1, 4}, Feed{45, 2, 2};

    struct Event
    {
        std::int64_t At, Id;
        int Input, Output;
        bool Field;
        bool operator==(const Event&) const = default;
    };

    struct Home
    {
        Batch Field, Pen;
        int MaterialLimit = 100;
        std::vector<Event> Events;
        bool bHired = true, bResumePending = false;
        std::int64_t ChangedAt = 1;
        int Seeds = 20, Grain = 0, Eggs = 0, Limit = 100;

        auto Log()
        {
            return [this](const Batch& Job, std::int64_t At, int Input, int Output)
            {
                Events.push_back({At, Job.Settled + 1, Input, Output, &Job == &Field});
            };
        }

        bool Step(std::int64_t Time)
        {
            return Advance(*this, {Seeds, Grain, Eggs, Limit}, Crop, Feed, Time, Log());
        }
        bool operator==(const Home&) const = default;
    };

    void Check(bool Passed, int Line)
    {
        if (Passed) return;
        std::fprintf(stderr, "farm_test.cpp:%d\n", Line);
        std::exit(1);
    }
}

int main()
{
    Home Manual;
    Manual.bHired = false;
    Check(Begin(Manual.Field, Crop, Manual.Seeds, Manual.Limit, 1, Manual.Log()) && Manual.Seeds == 19, __LINE__);
    Check(!Begin(Manual.Field, Crop, Manual.Seeds, Manual.Limit, 1, Manual.Log()) && !Manual.Step(30), __LINE__);
    int Seed = 0, Grain = 0;
    Check(Recover(Manual.Field, Seed, Grain) && Seed == 1 && Grain == 0, __LINE__);
    Check(Manual.Step(31) && !Manual.Step(31) && Manual.Field.bReady, __LINE__);
    Check(Recover(Manual.Field, Seed, Grain) && Seed == 1 && Grain == 4, __LINE__);
    Check(!Collect(Manual.Field, Manual.Grain, 3, 31, Manual.Log()) && Manual.Field.bReady, __LINE__);
    Check(Collect(Manual.Field, Manual.Grain, 4, 32, Manual.Log()) && Manual.Grain == 4 &&
        !Collect(Manual.Field, Manual.Grain, 8, 32, Manual.Log()), __LINE__);
    Check(Manual.Events == std::vector<Event>{{1, 1, 1, 0, true}, {32, 1, 0, 4, true}}, __LINE__);
    Check(Manual.Field.Settled == 1 && !Manual.Field.Due, __LINE__);

    // 扩容不能按新容量追发历史产量；缩容也不能让仓储超限。
    Home Small;
    Small.Pen.bBuilt = false;
    Small.Grain = 16;
    Small.Limit = 20;
    Check(Small.Step(1) && Small.MaterialLimit == 20, __LINE__);
    auto Expanded = Small;
    Check(Small.Step(301) && Small.Grain == 20 && Small.Seeds == 19 && !Small.Field.Due, __LINE__);
    Expanded.Limit = 2048;
    Check(Expanded.Step(301) && Expanded.Grain == 20 && Expanded.Seeds == 18 && Expanded.Field.Due == 331 &&
          Expanded.MaterialLimit == 2048 && Expanded.Events.back() == Event{301, 2, 1, 0, true}, __LINE__);
    Expanded.Limit = 20;
    Check(Expanded.Step(361) && Expanded.Field.bReady && Expanded.Grain == 20 && Expanded.MaterialLimit == 20,
        __LINE__);
    Small.Limit = 21;
    Check(!Small.Step(302) && Small.MaterialLimit == 21 && Small.Events.size() == 2, __LINE__);

    // 无原料时不能在补货后追溯开工，满仓只保留一份待领产物。
    Home Paused;
    Paused.Seeds = 0;
    Check(!Paused.Step(2000), __LINE__);
    Paused.Seeds = 10;
    Check(Paused.Step(4000) && Paused.Field.Due == 4030 && Paused.Seeds == 9, __LINE__);
    Paused.Grain = Paused.Eggs = Paused.Limit;
    Check(Paused.Step(9000) && Paused.Field.bReady && !Paused.Step(12000), __LINE__);
    Paused.Grain = 0;
    Check(Paused.Step(15000) && Paused.Field.Settled == 1 && Paused.Field.Due == 15030, __LINE__);
    Check(!Paused.Step(14999) && Paused.Seeds == 8, __LINE__);

    // 仓满时补料也要推进时间。回拨后腾出空间，重登与持续在线按同一时刻开工。
    Home Full;
    Full.Pen.bBuilt = false;
    Full.Grain = Full.Limit;
    Full.Seeds = 1;
    Checkpoint(Full, 300, Full.Limit);
    Check(!Full.Step(300) && Full.ChangedAt == 300, __LINE__);
    Full.Grain -= Crop.Output;
    Checkpoint(Full, 100, Full.Limit);
    Check(NextDue(Full) == 300 && !Full.Step(299) && Full.Events.empty(), __LINE__);
    auto Relog = Full;
    Checkpoint(Relog, 350, Relog.Limit);
    Check(Full.Step(300) && Full.Step(330) && Relog.Step(350) && !Relog.Step(350), __LINE__);
    Check(Full.Events == Relog.Events && Relog.Events == std::vector<Event>{
        {300, 1, 1, 0, true}, {330, 1, 0, 4, true}} && Relog.Grain == Full.Limit &&
        !Relog.Seeds && !Relog.bResumePending, __LINE__);

    // 回拨中分次补料或撤料，以追平时的实际库存为准，不能留下空转事件。
    Home Barn;
    Barn.Field.bBuilt = false;
    Barn.Grain = 1;
    Checkpoint(Barn, 300, Barn.Limit);
    Check(!Barn.Step(300), __LINE__);
    ++Barn.Grain;
    Checkpoint(Barn, 100, Barn.Limit);
    auto Withdrawn = Barn;
    --Withdrawn.Grain;
    Checkpoint(Withdrawn, 200, Withdrawn.Limit);
    Check(!Withdrawn.Step(350) && !NextDue(Withdrawn) && Withdrawn.Events.empty(), __LINE__);
    Check(Barn.Step(350) && Barn.Eggs == 2 && Barn.Events.front().At == 300 &&
        Barn.Events.back().At == 345 && !NextDue(Barn), __LINE__);

    // 补算封顶后保留最后一批的进度。读档、重复请求和时钟回拨都不能重复派发。
    Home Away;
    Check(Away.Step(1) && Away.Step(86401), __LINE__);
    Check(Away.Field.Settled == 10 && Away.Pen.Settled == 6 && Away.Grain == 26 &&
        Away.Eggs == 12 && Away.Seeds == 9 && Away.Field.Due == 86431 && Away.Pen.Due == 86446, __LINE__);
    Home AtCap;
    Check(AtCap.Step(1) && AtCap.Step(301) && AtCap.Events == Away.Events && Away.Events[1].At == 31, __LINE__);
    auto Deferred = Home{};
    Checkpoint(Deferred, 2, Deferred.Limit);
    Checkpoint(Deferred, 1, Deferred.Limit);
    Check(Deferred.Step(86402) && Deferred.Field.Settled == Away.Field.Settled &&
        Deferred.Pen.Settled == Away.Pen.Settled && Deferred.Field.Due == 86432 &&
        Deferred.Pen.Due == 86447 && Deferred.Events.front().At == 2, __LINE__);
    const auto Saved = Away;
    Check(!Away.Step(86401) && !Away.Step(1) && Away == Saved, __LINE__);
    Away.bHired = false;
    Check(Away.Step(86446) && Away.Field.bReady && Away.Pen.bReady && Away.Seeds == 9, __LINE__);

    // 已在线 29 秒不占离线额度。超出上限后下一批仍应只差一秒。
    Home Leaving;
    Check(Leaving.Step(1), __LINE__);
    Checkpoint(Leaving, 30, Leaving.Limit);
    Checkpoint(Leaving, 29, Leaving.Limit);
    Checkpoint(Leaving, 31, Leaving.Limit);
    Check(Leaving.ChangedAt == 30, __LINE__);
    for (int Elapsed : {300, 301, 86400})
    {
        auto Returning = Leaving;
        const auto Now = 30 + Elapsed;
        Check(Returning.Step(Now) && Returning.Field.Settled == 10 && Returning.Field.Due == Now + 1, __LINE__);
        Check(!Returning.Step(Now) && Returning.Step(Now + 1) && Returning.Field.Settled == 11, __LINE__);
    }

    // 单次结算与逐秒执行一致，含同秒产粮投喂、缺料和满仓。
    for (int Limit = 1; Limit <= 15; ++Limit)
        for (int Stock = 0; Stock <= Limit; ++Stock)
        {
            Home Online;
            Online.Limit = Online.Seeds = Limit;
            Online.Grain = Stock;
            Online.Step(1);
            auto Restart = Online;
            for (int Time = 2; Time <= 301; ++Time) Online.Step(Time);
            Restart.Step(301);
            Check(Online.Field == Restart.Field && Online.Pen == Restart.Pen && Online.Events == Restart.Events &&
                Online.Seeds == Restart.Seeds && Online.Grain == Restart.Grain && Online.Eggs == Restart.Eggs, __LINE__);
            int Seeds = Limit, GrainTotal = Stock, Eggs = 0;
            for (const auto& E : Restart.Events)
            {
                Seeds -= E.Field ? E.Input : 0;
                GrainTotal += E.Field ? E.Output : -E.Input;
                Eggs += E.Field ? 0 : E.Output;
            }
            Check(Seeds == Restart.Seeds && GrainTotal == Restart.Grain && Eggs == Restart.Eggs, __LINE__);
            Check(Valid(Restart.Field, Restart.ChangedAt) && Valid(Restart.Pen, Restart.ChangedAt), __LINE__);
        }
    auto Broken = Saved.Field;
    Broken.Output = 0;
    Check(!Valid(Broken, Saved.ChangedAt), __LINE__);
}
