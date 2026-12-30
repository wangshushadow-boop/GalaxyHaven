#include "Production/GHFarmRules.h"
#include <cstdio>
#include <cstdlib>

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

    struct Home
    {
        Batch Field, Pen;
        bool bHired = true;
        std::int64_t ChangedAt = 1;
        int Seeds = 20, Grain = 0, Eggs = 0, Limit = 100;

        bool Step(std::int64_t Time)
        {
            return Advance(*this, {Seeds, Grain, Eggs, Limit}, Crop, Feed, Time);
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
    Check(Begin(Manual.Field, Crop, Manual.Seeds, Manual.Limit, 1) && Manual.Seeds == 19, __LINE__);
    Check(!Begin(Manual.Field, Crop, Manual.Seeds, Manual.Limit, 1) && !Manual.Step(30), __LINE__);
    int Seed = 0, Grain = 0;
    Check(Recover(Manual.Field, Seed, Grain) && Seed == 1 && Grain == 0, __LINE__);
    Check(Manual.Step(31) && !Manual.Step(31) && Manual.Field.bReady, __LINE__);
    Check(Recover(Manual.Field, Seed, Grain) && Seed == 1 && Grain == 4, __LINE__);
    Check(!Collect(Manual.Field, Manual.Grain, 3) && Manual.Field.bReady, __LINE__);
    Check(Collect(Manual.Field, Manual.Grain, 4) && Manual.Grain == 4 && !Collect(Manual.Field, Manual.Grain, 8), __LINE__);
    Check(Manual.Field.Settled == 1 && !Manual.Field.Due, __LINE__);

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

    // 补算封顶后保留最后一批的进度。读档、重复请求和时钟回拨都不能重复派发。
    Home Away;
    Check(Away.Step(1) && Away.Step(86401), __LINE__);
    Check(Away.Field.Settled == 10 && Away.Pen.Settled == 6 && Away.Grain == 26 &&
        Away.Eggs == 12 && Away.Seeds == 9 && Away.Field.Due == 86431 && Away.Pen.Due == 86446, __LINE__);
    const auto Saved = Away;
    Check(!Away.Step(86401) && !Away.Step(1) && Away == Saved, __LINE__);
    Away.bHired = false;
    Check(Away.Step(86446) && Away.Field.bReady && Away.Pen.bReady && Away.Seeds == 9, __LINE__);

    // 已在线 29 秒不占离线额度。超出上限后下一批仍应只差一秒。
    Home Leaving;
    Check(Leaving.Step(1), __LINE__);
    Checkpoint(Leaving, 30);
    Checkpoint(Leaving, 29);
    Checkpoint(Leaving, 31);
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
            Check(Online.Field == Restart.Field && Online.Pen == Restart.Pen &&
                  Online.Seeds == Restart.Seeds && Online.Grain == Restart.Grain && Online.Eggs == Restart.Eggs, __LINE__);
            Check(Valid(Restart.Field, Restart.ChangedAt) && Valid(Restart.Pen, Restart.ChangedAt), __LINE__);
        }
    auto Broken = Saved.Field;
    Broken.Output = 0;
    Check(!Valid(Broken, Saved.ChangedAt), __LINE__);
}
