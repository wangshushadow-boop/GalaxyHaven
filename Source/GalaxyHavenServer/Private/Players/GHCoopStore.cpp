#include "Players/GHCharacterStore.h"
#include "Coop/GHCoopComponent.h"
#include "Misc/Crc.h"
#include "Players/GHCharacterRecord.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SQLitePreparedStatement.h"

namespace
{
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
        if (!Query.GetColumnValueByIndex(1, Observed) || Observed < State.Updated ||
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
    constexpr uint8 Schema = 2;
    uint8 Version = Schema, Key = uint8(Topic);
    Stream << Version << Key << Data.Revision << Data.Updated;
    if (Version != Schema || Key != uint8(Topic) || Data.Revision <= 0 || Data.Updated <= 0) return false;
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

bool FGHCharacterStore::ReadCoop(uint32 Seed, EGHCoopTopic Topic, FGHCoopState& Out)
{
    if (Topic > EGHCoopTopic::Frontier || !Open(Seed) ||
        (Topic == EGHCoopTopic::Guild && !OpenGuildLedger()) ||
        !OpenRecovery(Expiries) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Coop(topic INTEGER PRIMARY KEY,revision INTEGER NOT NULL,")
            TEXT("crc INTEGER NOT NULL,data BLOB NOT NULL)")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS CoopLedger(topic INTEGER NOT NULL,revision INTEGER NOT NULL,")
            TEXT("player TEXT NOT NULL,planet TEXT NOT NULL,action INTEGER NOT NULL,at_sec INTEGER NOT NULL,")
            TEXT("coins INTEGER NOT NULL,materials TEXT NOT NULL,PRIMARY KEY(topic,revision)) WITHOUT ROWID"))) return false;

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
    const bool bRecorded = !bSystem || RecordRecovery(Expiries, Topic, Next);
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
    if (!bRecorded && !bCommitted)
        UE_LOG(LogTemp, Error, TEXT("协作到期库与主库均未写入，请恢复存储并等待重试成功。主题 %d"), int32(Topic));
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

    FGHCoopState Battle, Guild;
    Battle.StartClock(1000, 0.);
    Guild.Updated = 1060;
    Guild.StartClock(1002, 2.);
    TestTrue(TEXT("公会存档时间偏快一分钟，不改变战区已过秒数"),
        Guild.TimeAt(3.) == 1061 && Battle.TimeAt(3.) == 1003);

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

    // 副库写完后主库提交失败，进程重启时仍是交战状态，机器时间退回开战前。
    auto Ended = Battle;
    ++Ended.Revision;
    Ended.Updated = Battle.Frontier.Until;
    if (!AdvanceFrontier(Ended.Frontier, Ended.Updated) || !RecordRecovery(Db, T::Frontier, Ended) ||
        !Recover(Db, T::Frontier, Battle)) return false;
    Battle.StartClock(900, 20.);
    TestTrue(TEXT("只能补算原胜负，不接受迟到的第二道指令"),
        AdvanceFrontier(Battle.Frontier, Battle.TimeAt(20.)) && Battle.Frontier.Winner == TEXT("a") &&
        Battle.Frontier.Prizes.Num() == 1 && !AdvanceFrontier(Battle.Frontier, Battle.TimeAt(21.)));
    TestTrue(TEXT("主库已提交则忽略旧记录"), Recover(Db, T::Frontier, Ended) && Ended.Frontier.Prizes.Num() == 1);

    FGHCoopState Rescue;
    Rescue.Revision = 3;
    Rescue.Updated = 80;
    Rescue.Expedition.bAccepted = true;
    Rescue.Expedition.Captain = TEXT("a");
    Rescue.Expedition.Partner = TEXT("b");
    Rescue.Expedition.Planet = TEXT("A1");
    Rescue.Expedition.EventId = 2;
    Rescue.Expedition.Deadline = 100;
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
