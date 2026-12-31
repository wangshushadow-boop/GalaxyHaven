#include "Players/GHBootClock.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"

namespace GH::Time
{
    // 在启服事务中先写计时原点和运行标记，再开放租约与市场。同次开机重启沿用原点，
    // 即使到期时两库都拒写，也能从系统启动后的实际经过时间重建截止状态。
    bool FServerCalendar::Start(FSQLiteDatabase& Database, bool& bInterrupted)
    {
        const auto Tick = ReadBootClock();
        const auto Utc = FDateTime::UtcNow();
        const int64 UtcMs = Utc.ToUnixTimestamp() * 1000 + Utc.GetMillisecond();
        if (Tick.Millis < 0 || UtcMs <= 0 || !Database.Execute(
            TEXT("CREATE TABLE IF NOT EXISTS Calendar(id INTEGER PRIMARY KEY CHECK(id=1),boot TEXT NOT NULL,")
            TEXT("origin INTEGER NOT NULL,started INTEGER NOT NULL,stopped INTEGER NOT NULL)"))) return false;
        constexpr auto Flags = ESQLitePreparedStatementFlags::None;
        using Step = ESQLitePreparedStatementStepResult;
        FSQLitePreparedStatement Query;
        if (!Query.Create(Database, TEXT("SELECT boot,origin,started,stopped FROM Calendar WHERE id=1"), Flags)) return false;
        const auto Row = Query.Step(nullptr);
        if (Row != Step::Row && Row != Step::Done) return false;
        const FString Boot = Tick.Boot.ToString();
        LastMs = UtcMs;
        bInterrupted = Row == Step::Done;
        if (Row == Step::Row)
        {
            FString Previous;
            int64 Origin = 0, Started = 0, Stopped = 0;
            if (!Query.GetColumnValueByIndex(0, Previous) || !Query.GetColumnValueByIndex(1, Origin) ||
                !Query.GetColumnValueByIndex(2, Started) || !Query.GetColumnValueByIndex(3, Stopped) ||
                Origin <= 0 || Started < 0 || Origin > MAX_int64 - FMath::Max(Tick.Millis, Started) ||
                (Stopped && Stopped < Origin + Started)) return false;
            const bool bContinuous = Tick.Boot.IsValid() && Boot == Previous && Tick.Millis >= Started &&
                Origin + Tick.Millis >= Stopped;
            LastMs = bContinuous ? Origin + Tick.Millis : FMath::Max(UtcMs, FMath::Max(Stopped, Origin + Started));
            bInterrupted = !bContinuous && !Stopped;
        }
        if (!Query.Destroy() || LastMs <= Tick.Millis) return false;
        OriginMs = LastMs - Tick.Millis;
        return Query.Create(Database, TEXT("INSERT OR REPLACE INTO Calendar(id,boot,origin,started,stopped) VALUES(1,?1,?2,?3,0)"), Flags) &&
            Query.SetBindingValueByIndex(1, Boot) && Query.SetBindingValueByIndex(2, OriginMs) &&
            Query.SetBindingValueByIndex(3, Tick.Millis) && Query.Execute();
    }

    int64 FServerCalendar::Sample() const
    {
        const int64 Tick = ReadBootClock().Millis;
        if (!OriginMs || Tick < 0 || Tick > MAX_int64 - OriginMs) return 0;
        LastMs = FMath::Max(LastMs, OriginMs + Tick);
        return LastMs;
    }

    int64 FServerCalendar::Now() const
    {
        return Sample() / 1000;
    }

    bool FServerCalendar::Stop(FSQLiteDatabase& Database) const
    {
        FSQLitePreparedStatement Save;
        const int64 At = Sample();
        return At && Save.Create(Database, TEXT("UPDATE Calendar SET stopped=?1 WHERE id=1"), ESQLitePreparedStatementFlags::None) &&
            Save.SetBindingValueByIndex(1, At) && Save.Execute();
    }
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCalendarRecoveryTest, "GalaxyHaven.Server.CalendarRecovery",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCalendarRecoveryTest::RunTest(const FString&)
{
    using GH::Time::FServerCalendar;
    FSQLiteDatabase Db;
    FServerCalendar First, Restart, Reboot;
    bool bInterrupted = false;
    if (!Db.Open(TEXT(":memory:"), ESQLiteDatabaseOpenMode::ReadWriteCreate) ||
        !First.Start(Db, bInterrupted)) return false;
    const int64 Before = First.Now();
    // 将已提交的原点提前一个租期，模拟进程退出后 UTC 比真实进度慢一天。
    if (!Db.Execute(TEXT("UPDATE Calendar SET origin=origin+86400000")) ||
        !Restart.Start(Db, bInterrupted)) return false;
    if (GH::Time::ReadBootClock().Boot.IsValid())
        TestTrue(TEXT("进程重启沿用原计时，双库来不及保存到期也不会回拨"),
            !bInterrupted && Restart.Now() >= Before + 86400);
    else TestTrue(TEXT("没有启动标识时拒绝猜测剩余租期"), bInterrupted);

    const int64 Last = Restart.Now();
    TestTrue(TEXT("只读主库不能确认停服"), Db.Execute(TEXT("PRAGMA query_only=ON")) &&
        !Restart.Stop(Db) && Db.Execute(TEXT("PRAGMA query_only=OFF")));
    TestTrue(TEXT("停服记录已写入"), Restart.Stop(Db));
    if (!Db.Execute(TEXT("UPDATE Calendar SET boot='other'")) || !Reboot.Start(Db, bInterrupted)) return false;
    TestTrue(TEXT("正常停服后不早于上次停服时间"), !bInterrupted && Reboot.Now() >= Last);
    TestTrue(TEXT("整机异常重启后不能确认未结租约与挂单"),
        Db.Execute(TEXT("UPDATE Calendar SET boot='other'")) && Reboot.Start(Db, bInterrupted) && bInterrupted);
    TestFalse(TEXT("拒绝异常时钟原点"), Db.Execute(TEXT("UPDATE Calendar SET origin=-1")) && Reboot.Start(Db, bInterrupted));
    return true;
}
#endif
