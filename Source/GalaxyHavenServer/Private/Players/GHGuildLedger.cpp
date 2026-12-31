#include "Players/GHCharacterStore.h"
#include "Coop/GHGuild.h"
#include "SQLitePreparedStatement.h"

bool FGHCharacterStore::OpenGuildLedger()
{
    return Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS GuildLedger(guild INTEGER NOT NULL,seq INTEGER NOT NULL,")
        TEXT("revision INTEGER NOT NULL,actor TEXT NOT NULL,planet TEXT NOT NULL,at_sec INTEGER NOT NULL,")
        TEXT("action INTEGER NOT NULL,material INTEGER NOT NULL,quantity INTEGER NOT NULL,balance INTEGER NOT NULL,")
        TEXT("fee INTEGER NOT NULL,PRIMARY KEY(guild,seq),UNIQUE(guild,revision)) WITHOUT ROWID"));
}

// 每次操作对每个受影响公会最多记一笔。发货、到站分别入账，退会和会长变更均不改变归属。
bool FGHCharacterStore::WriteGuildLedger(const FGHGuild& Guild, int64 Revision)
{
    if (Guild.Pending.IsEmpty()) return true;
    FSQLitePreparedStatement Insert;
    if (!Insert.Create(Database,
        TEXT("INSERT INTO GuildLedger(guild,seq,revision,actor,planet,at_sec,action,material,quantity,balance,fee) ")
        TEXT("VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11)"), ESQLitePreparedStatementFlags::None)) return false;
    for (const auto& Change : Guild.Pending)
    {
        const auto& E = Change.Entry;
        if (!E.Valid() || Change.GuildId <= 0 || Change.Seq <= 0 || Change.Seq > Revision ||
            !Insert.SetBindingValueByIndex(1, Change.GuildId) || !Insert.SetBindingValueByIndex(2, Change.Seq) ||
            !Insert.SetBindingValueByIndex(3, Revision) || !Insert.SetBindingValueByIndex(4, E.Actor) ||
            !Insert.SetBindingValueByIndex(5, E.Planet) || !Insert.SetBindingValueByIndex(6, E.At) ||
            !Insert.SetBindingValueByIndex(7, int32(E.Action)) || !Insert.SetBindingValueByIndex(8, E.Material) ||
            !Insert.SetBindingValueByIndex(9, E.Quantity) || !Insert.SetBindingValueByIndex(10, E.Balance) ||
            !Insert.SetBindingValueByIndex(11, E.Fee) || !Insert.Execute() || !ChangedOne()) return false;
        Insert.Reset();
    }
    return true;
}

bool FGHCharacterStore::ReadGuildLedger(uint32 Seed, int32 Slot, int32 Page, FGHGuild& View)
{
    using namespace GH::Coop;
    View.Ledger.Reset();
    View.Page = 0;
    if (!Galaxy || *Galaxy != Seed || !Players.IsValidIndex(Slot) || Page < 0) return false;
    // 从已过滤的服务端成员表确定公会，客户端只能提交页码。按序号直接定位，避免深分页扫描。
    const auto* Mine = View.Find(Players[Slot]);
    if (!Mine || Mine->Id <= 0) return false;
    if (!Mine->EntryCount) return Page == 0;
    const int64 Last = Mine->EntryCount - int64(Page) * LedgerPageSize;
    if (Last <= 0) return false;
    const int64 First = FMath::Max<int64>(1, Last - LedgerPageSize + 1);
    FSQLitePreparedStatement Query;
    if (!Query.Create(Database,
        TEXT("SELECT seq,actor,planet,at_sec,action,material,quantity,balance,fee FROM GuildLedger ")
        TEXT("WHERE guild=?1 AND seq BETWEEN ?2 AND ?3 ORDER BY seq DESC"), ESQLitePreparedStatementFlags::None) ||
        !Query.SetBindingValueByIndex(1, Mine->Id) || !Query.SetBindingValueByIndex(2, First) ||
        !Query.SetBindingValueByIndex(3, Last)) return false;
    TArray<FGHGuildEntry> Entries;
    for (int64 Expected = Last; Expected >= First; --Expected)
    {
        auto& E = Entries.AddDefaulted_GetRef();
        int64 Seq = 0;
        int32 Action = 0;
        if (Query.Step(nullptr) != ESQLitePreparedStatementStepResult::Row ||
            !Query.GetColumnValueByIndex(0, Seq) || Seq != Expected || !Query.GetColumnValueByIndex(1, E.Actor) ||
            !Query.GetColumnValueByIndex(2, E.Planet) || !Query.GetColumnValueByIndex(3, E.At) ||
            !Query.GetColumnValueByIndex(4, Action) || Action < 0 || Action > MAX_uint8 ||
            !Query.GetColumnValueByIndex(5, E.Material) || !Query.GetColumnValueByIndex(6, E.Quantity) ||
            !Query.GetColumnValueByIndex(7, E.Balance) || !Query.GetColumnValueByIndex(8, E.Fee)) return false;
        E.Action = uint8(Action);
        if (!E.Valid()) return false;
    }
    View.Ledger = MoveTemp(Entries);
    View.Page = Page;
    return true;
}
