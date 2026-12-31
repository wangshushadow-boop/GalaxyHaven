#include "Players/GHCharacterStore.h"
#include "Coop/GHCoopComponent.h"
#include "Misc/Crc.h"
#include "Players/GHCharacterRecord.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SQLitePreparedStatement.h"

namespace
{
    const int64 MaxCoopTime = FDateTime::MaxValue().ToUnixTimestamp();
    constexpr int32 MaxCoopBytes = 1024 * 1024;
    constexpr auto PrepareCoop = ESQLitePreparedStatementFlags::None;

    bool OpenRecovery(FSQLiteDatabase& Db)
    {
        return Db.Execute(TEXT("CREATE TABLE IF NOT EXISTS CoopRecovery(topic INTEGER PRIMARY KEY,")
            TEXT("revision INTEGER NOT NULL CHECK(revision>0),observed INTEGER NOT NULL CHECK(observed>0),")
            TEXT("seats INTEGER NOT NULL CHECK(seats BETWEEN 0 AND 3))"));
    }

    // 只记录可从原版本重算的系统事实，不在副库复制钱包、奖池或公会仓。
    bool RecordRecovery(FSQLiteDatabase& Db, EGHCoopTopic Topic, const FGHCoopState& Next)
    {
        const int32 Seats = Topic == EGHCoopTopic::Expedition ? Next.Expedition.Credit : 0;
        FSQLitePreparedStatement Save;
        return Save.Create(Db,
            TEXT("INSERT INTO CoopRecovery(topic,revision,observed,seats) VALUES(?1,?2,?3,?4) ")
            TEXT("ON CONFLICT(topic) DO UPDATE SET revision=?2,observed=?3,seats=?4 ")
            TEXT("WHERE revision<?2 OR (revision=?2 AND observed<=?3)"), PrepareCoop) &&
            Save.SetBindingValueByIndex(1, int32(Topic)) && Save.SetBindingValueByIndex(2, Next.Revision - 1) &&
            Save.SetBindingValueByIndex(3, Next.Updated) && Save.SetBindingValueByIndex(4, Seats) && Save.Execute();
    }

    bool Recover(FSQLiteDatabase& Db, EGHCoopTopic Topic, FGHCoopState& State)
    {
        FSQLitePreparedStatement Query;
        if (!Query.Create(Db, TEXT("SELECT revision,observed,seats FROM CoopRecovery WHERE topic=?1"), PrepareCoop) ||
            !Query.SetBindingValueByIndex(1, int32(Topic))) return false;
        const auto Step = Query.Step(nullptr);
        if (Step == ESQLitePreparedStatementStepResult::Done) return true;
        int64 Revision = 0, Observed = 0;
        int32 Seats = 0;
        if (Step != ESQLitePreparedStatementStepResult::Row || !Query.GetColumnValueByIndex(0, Revision) ||
            Revision <= 0 || Revision > State.Revision) return false;
        if (Revision < State.Revision) return true; // 主库已经提交，不重放。
        if (!Query.GetColumnValueByIndex(1, Observed) || Observed < State.Updated || Observed > MaxCoopTime ||
            !Query.GetColumnValueByIndex(2, Seats) || Seats < 0 || Seats > GH::Coop::BothRescuers) return false;
        if (Seats)
        {
            const auto& Rescue = State.Expedition;
            if (Topic != EGHCoopTopic::Expedition || !Rescue.bAccepted || Rescue.Planet.IsEmpty() ||
                Rescue.Deadline <= Observed || !(Seats & ~Rescue.Credit)) return false;
            State.PendingRescue = {Rescue.EventId, uint8(Seats)};
        }
        State.Updated = Observed;
        return true;
    }
}

// 只保存本次变更的主题。校验主题、物品索引和版本，禁止损坏的存档退回初始状态。
bool FGHCharacterStore::SerializeCoop(FArchive& Stream, EGHCoopTopic Topic, FGHCoopState& Data)
{
    constexpr uint8 Schema = 3;
    uint8 Version = Schema, Key = uint8(Topic);
    Stream << Version << Key << Data.Revision << Data.Updated << Data.Boot << Data.OriginMs;
    if (Version != Schema || Key != uint8(Topic) || Data.Revision <= 0 || Data.Updated <= 0 ||
        Data.Updated > MaxCoopTime || Data.OriginMs > Data.Updated * 1000) return false;
    const auto Save = [&](auto& State)
    {
        return SerializeRecord(Stream, State.StaticStruct(), &State) && State.Valid();
    };
    switch (Topic)
    {
    case EGHCoopTopic::Expedition: return Save(Data.Expedition);
    case EGHCoopTopic::Guild: return Save(Data.Guild);
    case EGHCoopTopic::Frontier: return Save(Data.Frontier);
    default: return false;
    }
}

// 主库与 ready 同事务建表，副库允许首次初始化中断后重试。已启用的存档不能补空表。
bool FGHCharacterStore::OpenCoop(bool bInitialize)
{
    if (bInitialize && (!OpenRecovery(Expiries) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Coop(topic INTEGER PRIMARY KEY,revision INTEGER NOT NULL,")
            TEXT("crc INTEGER NOT NULL,data BLOB NOT NULL)")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS CoopLedger(topic INTEGER NOT NULL,revision INTEGER NOT NULL,")
            TEXT("player TEXT NOT NULL,planet TEXT NOT NULL,action INTEGER NOT NULL,at_sec INTEGER NOT NULL,")
            TEXT("coins INTEGER NOT NULL,materials TEXT NOT NULL,PRIMARY KEY(topic,revision)) WITHOUT ROWID")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS GuildLedger(guild INTEGER NOT NULL,seq INTEGER NOT NULL,")
            TEXT("revision INTEGER NOT NULL,actor TEXT NOT NULL,planet TEXT NOT NULL,at_sec INTEGER NOT NULL,")
            TEXT("action INTEGER NOT NULL,material INTEGER NOT NULL,quantity INTEGER NOT NULL,balance INTEGER NOT NULL,")
            TEXT("fee INTEGER NOT NULL,PRIMARY KEY(guild,seq),UNIQUE(guild,revision)) WITHOUT ROWID")))) return false;

    return Database.Execute(TEXT("SELECT topic,revision,crc,data FROM Coop LIMIT 0")) &&
        Database.Execute(TEXT("SELECT topic,revision,player,planet,action,at_sec,coins,materials FROM CoopLedger LIMIT 0")) &&
        Database.Execute(TEXT("SELECT guild,seq,revision,actor,planet,at_sec,action,material,quantity,balance,fee FROM GuildLedger LIMIT 0")) &&
        Expiries.Execute(TEXT("SELECT topic,revision,observed,seats FROM CoopRecovery LIMIT 0"));
}

bool FGHCharacterStore::ReadCoop(uint32 Seed, EGHCoopTopic Topic, FGHCoopState& Out)
{
    if (Topic > EGHCoopTopic::Frontier || !Open(Seed)) return false;
    FSQLitePreparedStatement ReadState;
    if (!ReadState.Create(Database, TEXT("SELECT revision,crc,data FROM Coop WHERE topic=?1"), PrepareCoop) ||
        !ReadState.SetBindingValueByIndex(1, int32(Topic))) return false;
    const auto Step = ReadState.Step(nullptr);
    if (Step == ESQLitePreparedStatementStepResult::Done)
    {
        Out = {};
        return Recover(Expiries, Topic, Out);
    }
    int64 Revision = 0;
    int32 CRC = 0;
    TArray<uint8> Data;
    if (Step != ESQLitePreparedStatementStepResult::Row || !ReadState.GetColumnValueByIndex(0, Revision) ||
        !ReadState.GetColumnValueByIndex(1, CRC) || !ReadState.GetColumnValueByIndex(2, Data) ||
        Data.IsEmpty() || Data.Num() > MaxCoopBytes || uint32(CRC) != FCrc::MemCrc32(Data.GetData(), Data.Num())) return false;
    FGHCoopState Loaded;
    FMemoryReader Stream(Data, true);
    if (!SerializeCoop(Stream, Topic, Loaded) || !Stream.AtEnd() || Loaded.Revision != Revision ||
        !Recover(Expiries, Topic, Loaded)) return false;
    Out = MoveTemp(Loaded);
    return true;
}

bool FGHCharacterStore::WriteCoop(uint32 Seed, EGHCoopTopic Topic, FGHCoopState& Next, int32 Slot,
    const GH::Coop::FContext& Context, const GH::Coop::FEffect& Effect, FGHCharacterRecord* Record)
{
    const bool bSystem = Slot == INDEX_NONE;
    if (!Galaxy || *Galaxy != Seed || Context.Now != Next.Updated || Effect.ChangesAssets() != (Record != nullptr) ||
        (bSystem ? Record || !Context.Me.IsEmpty() || Next.Revision <= 1 :
            !Players.IsValidIndex(Slot) || Players[Slot] != Context.Me) ||
        (Record && Context.Planet != Record->Planet)) return false;
    TArray<uint8> Data;
    FMemoryWriter Stream(Data, true);
    if (!SerializeCoop(Stream, Topic, Next) || Data.Num() > MaxCoopBytes) return false;

    // 先在独立到期库记下时间和贡献。主库失败后按同一版本重算，角色操作仍只在主库提交。
    // 计时中断由旧档的启动标识决定。主库失败仍按旧档中止，不能把新 UTC 写成旧局的超时证据。
    const bool bRecorded = !bSystem || (!Next.bInterrupted && RecordRecovery(Expiries, Topic, Next));
    const bool bCommitted = CommitChange(Seed, Slot, Record, [&]
    {
        FSQLitePreparedStatement Query;
        const TCHAR* Sql = Next.Revision == 1 ?
            TEXT("INSERT INTO Coop(topic,revision,crc,data) VALUES(?1,?2,?3,?4)") :
            TEXT("UPDATE Coop SET revision=?2,crc=?3,data=?4 WHERE topic=?1 AND revision=?2-1");
        const bool bSaved = Query.Create(Database, Sql, PrepareCoop) &&
            Query.SetBindingValueByIndex(1, int32(Topic)) && Query.SetBindingValueByIndex(2, Next.Revision) &&
            Query.SetBindingValueByIndex(3, int32(FCrc::MemCrc32(Data.GetData(), Data.Num()))) &&
            Query.SetBindingValueByIndex(4, TConstArrayView<uint8>(Data), false) && Query.Execute();
        if (!Record && Next.Guild.Pending.IsEmpty()) return bSaved;
        if (!bSaved || !ChangedOne()) return false;
        if (Topic == EGHCoopTopic::Guild && !WriteGuildLedger(Next.Guild, Next.Revision)) return false;
        if (!Record) return true;
        FString Materials;
        for (int32 I = 0; I < GH::Inventory::MaterialCount(); ++I)
            if (Effect.Materials[I]) Materials += FString::Printf(TEXT("%d=%d "), I, Effect.Materials[I]);
        FSQLitePreparedStatement Ledger;
        return Ledger.Create(Database,
            TEXT("INSERT INTO CoopLedger(topic,revision,player,planet,action,at_sec,coins,materials) VALUES(?1,?2,?3,?4,?5,?6,?7,?8)"),
            PrepareCoop) &&
            Ledger.SetBindingValueByIndex(1, int32(Topic)) && Ledger.SetBindingValueByIndex(2, Next.Revision) &&
            Ledger.SetBindingValueByIndex(3, Context.Me) && Ledger.SetBindingValueByIndex(4, Context.Planet) &&
            Ledger.SetBindingValueByIndex(5, int32(Context.Action)) && Ledger.SetBindingValueByIndex(6, Context.Now) &&
            Ledger.SetBindingValueByIndex(7, Effect.Coins) && Ledger.SetBindingValueByIndex(8, Materials) && Ledger.Execute();
    });
    if (!bCommitted && !bRecorded)
        UE_LOG(LogTemp, Error, TEXT("协作结算未提交，操作已暂停，请恢复存储并等待重试成功。主题 %d"), int32(Topic));
    return bCommitted;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCoopRecoveryTest, "GalaxyHaven.Server.CoopRecovery",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCoopRecoveryTest::RunTest(const FString&)
{
    using namespace GH::Coop;
    using T = EGHCoopTopic;
    FSQLiteDatabase Db;
    if (!Db.Open(TEXT(":memory:"), ESQLiteDatabaseOpenMode::ReadWriteCreate) || !OpenRecovery(Db)) return false;

    const FGuid Boot(1, 2, 3, 4);
    const GH::Time::FBootClock Reboot{FGuid(1, 2, 3, 5), 800};
    FGHCoopState Battle, Guild;
    Battle.StartClock({Boot, 250}, 1000);
    Guild.Updated = 1060;
    Guild.StartClock({Boot, 2250}, 1002);
    TestTrue(TEXT("公会存档时间偏快一分钟，不改变战区已过秒数"),
        Guild.TimeAt(3250) == 1061 && Battle.TimeAt(3250) == 1003);

    FContext C;
    C.bHub = C.bShip = C.bFrontier = true;
    const auto Order = [&](const TCHAR* Me, const TCHAR* Peer, EFrontier Action, int64 At)
    {
        C.Me = Me;
        C.Peer = Peer;
        C.Action = uint8(Action);
        C.Now = Battle.Updated = At;
        ++Battle.Revision;
        FEffect Effect;
        return ApplyFrontier(Battle.Frontier, C, Effect).IsEmpty();
    };
    if (!Order(TEXT("a"), TEXT("b"), EFrontier::Join, 1000) ||
        !Order(TEXT("b"), TEXT("a"), EFrontier::Join, 1000) ||
        !Order(TEXT("a"), TEXT("b"), EFrontier::Fire, 1001)) return false;

    auto Reload = Battle;
    Reload.StartClock({Boot, 3250}, 1063);
    TestTrue(TEXT("校快一分钟后重启仍只经过三秒，不发奖金"),
        Reload.TimeAt(3250) == 1003 && !Reload.Advance(T::Frontier, Reload.TimeAt(3250)) &&
        Reload.Frontier.Prizes.IsEmpty());
    Reload.StartClock({Boot, 45249}, 900);
    TestTrue(TEXT("两库均未写入时从原开机时刻补算，反复重启不延长回合"),
        !Reload.Advance(T::Frontier, Reload.TimeAt(45249)) &&
        Reload.Advance(T::Frontier, Reload.TimeAt(45250)) && Reload.Frontier.Winner == TEXT("a") &&
        Reload.Frontier.Prizes.Num() == 1 && !Reload.Advance(T::Frontier, Reload.TimeAt(45251)));

    auto Interrupted = Battle;
    Interrupted.StartClock(Reboot, 1063);
    TestTrue(TEXT("跨系统启动不能凭单方指令判胜，双方各退一份押金"),
        Interrupted.Advance(T::Frontier, Interrupted.TimeAt(Reboot.Millis)) &&
        Interrupted.Frontier.Result == EGHFrontierResult::Interrupted && Interrupted.Frontier.Winner.IsEmpty() &&
        Interrupted.Frontier.Prizes.Num() == 2 && Interrupted.Frontier.Prizes[0].Coins == FGHFrontier::Stake &&
        Interrupted.Frontier.Prizes[1].Coins == FGHFrontier::Stake && Interrupted.Frontier.Valid());

    // 副库写完后主库提交失败，进程重启时仍是交战状态，机器时间退回开战前。
    auto Ended = Battle;
    ++Ended.Revision;
    Ended.Updated = Battle.Frontier.Until;
    if (!AdvanceFrontier(Ended.Frontier, Ended.Updated) || !RecordRecovery(Db, T::Frontier, Ended) ||
        !Recover(Db, T::Frontier, Battle)) return false;
    auto Confirmed = Battle;
    Confirmed.StartClock(Reboot, 900);
    TestTrue(TEXT("跨系统启动保留到期库已确认的单方超时结果"),
        Confirmed.Advance(T::Frontier, Confirmed.TimeAt(Reboot.Millis)) && Confirmed.Frontier.Valid() &&
        Confirmed.Frontier.Prizes.Num() == 1 && Confirmed.Frontier.Prizes[0].Pilot == TEXT("a") &&
        Confirmed.Frontier.Prizes[0].Coins == 2 * FGHFrontier::Stake);
    Battle.StartClock({Boot, 45250}, 900);
    TestTrue(TEXT("只能补算原胜负，不接受迟到的第二道指令"),
        Battle.Advance(T::Frontier, Battle.TimeAt(45250)) && Battle.Frontier.Winner == TEXT("a") &&
        Battle.Frontier.Prizes.Num() == 1 && !Battle.Advance(T::Frontier, Battle.TimeAt(46250)));
    TestTrue(TEXT("主库已提交则忽略旧记录"), Recover(Db, T::Frontier, Ended) && Ended.Frontier.Prizes.Num() == 1);

    FGHCoopState Rescue;
    Rescue.StartClock({Boot, 250}, 80);
    Rescue.Revision = 3;
    Rescue.Updated = 80;
    Rescue.Expedition.bAccepted = true;
    Rescue.Expedition.Captain = TEXT("a");
    Rescue.Expedition.Partner = TEXT("b");
    Rescue.Expedition.Planet = TEXT("A1");
    Rescue.Expedition.EventId = 2;
    Rescue.Expedition.Deadline = 100;
    auto Lost = Rescue;
    Lost.StartClock(Reboot, 85);
    TestTrue(TEXT("跨系统启动不能重开时间不明的救援"),
        Lost.Advance(T::Expedition, Lost.TimeAt(Reboot.Millis)) && !Lost.Expedition.Deadline);
    auto After = Rescue;
    ++After.Revision;
    After.Updated = 90;
    After.Expedition.Credit = BothRescuers;
    auto Reloaded = Rescue;
    TestTrue(TEXT("同一击败的两份凭据同时恢复"), RecordRecovery(Db, T::Expedition, After) &&
        Recover(Db, T::Expedition, Reloaded) && Reloaded.PendingRescue.Seats == BothRescuers &&
        Reloaded.PendingRescue.EventId == Rescue.Expedition.EventId);
    After.Updated = 100;
    TestTrue(TEXT("到期优先于未提交的贡献，回拨不能重开"),
        AdvanceExpedition(After.Expedition, 100) && RecordRecovery(Db, T::Expedition, After) &&
        Recover(Db, T::Expedition, Rescue) && !Rescue.PendingRescue.Seats &&
        AdvanceExpedition(Rescue.Expedition, Rescue.Updated) && !Rescue.Expedition.Deadline);
    Db.Close();
    return true;
}
#endif
