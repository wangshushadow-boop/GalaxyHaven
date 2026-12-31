#include "Players/GHCharacterStore.h"
#include "Coop/GHCoopComponent.h"
#include "Misc/Crc.h"
#include "Players/GHCharacterRecord.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SQLitePreparedStatement.h"

static constexpr int32 MaxCoopBytes = 1024 * 1024;

// 只保存本次变更的主题。校验主题、物品索引和版本，禁止损坏的存档退回初始状态。
bool FGHCharacterStore::SerializeCoop(FArchive& Stream, EGHCoopTopic Topic, FGHCoopState& Data)
{
    uint8 Key = uint8(Topic);
    Stream << Key << Data.Revision << Data.Updated;
    if (Key != uint8(Topic) || Data.Revision <= 0 || Data.Updated <= 0) return false;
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
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Coop(topic INTEGER PRIMARY KEY,revision INTEGER NOT NULL,")
            TEXT("crc INTEGER NOT NULL,data BLOB NOT NULL)")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS CoopLedger(topic INTEGER NOT NULL,revision INTEGER NOT NULL,")
            TEXT("player TEXT NOT NULL,planet TEXT NOT NULL,action INTEGER NOT NULL,at_sec INTEGER NOT NULL,")
            TEXT("coins INTEGER NOT NULL,materials TEXT NOT NULL,PRIMARY KEY(topic,revision)) WITHOUT ROWID"))) return false;

    FSQLitePreparedStatement ReadState;
    if (!ReadState.Create(Database, TEXT("SELECT revision,crc,data FROM Coop WHERE topic=?1"), ESQLitePreparedStatementFlags::None) ||
        !ReadState.SetBindingValueByIndex(1, int32(Topic))) return false;
    const auto Step = ReadState.Step(nullptr);
    if (Step == ESQLitePreparedStatementStepResult::Done)
    {
        Out = {};
        return true;
    }
    int64 Revision = 0;
    int32 CRC = 0;
    TArray<uint8> Data;
    if (Step != ESQLitePreparedStatementStepResult::Row || !ReadState.GetColumnValueByIndex(0, Revision) ||
        !ReadState.GetColumnValueByIndex(1, CRC) || !ReadState.GetColumnValueByIndex(2, Data) ||
        Data.IsEmpty() || Data.Num() > MaxCoopBytes || uint32(CRC) != FCrc::MemCrc32(Data.GetData(), Data.Num())) return false;
    FGHCoopState Loaded;
    FMemoryReader Stream(Data, true);
    if (!SerializeCoop(Stream, Topic, Loaded) || !Stream.AtEnd() || Loaded.Revision != Revision) return false;
    Out = MoveTemp(Loaded);
    return true;
}

bool FGHCharacterStore::WriteCoop(uint32 Seed, EGHCoopTopic Topic, FGHCoopState& Next, int32 Slot,
    const GH::Coop::FContext& Context, const GH::Coop::FEffect& Effect, FGHCharacterRecord* Record)
{
    if (!Galaxy || *Galaxy != Seed || !Players.IsValidIndex(Slot) || Players[Slot] != Context.Me ||
        Context.Now != Next.Updated || Effect.ChangesAssets() != (Record != nullptr) ||
        (Record && Context.Planet != Record->Planet)) return false;
    TArray<uint8> Data;
    FMemoryWriter Stream(Data, true);
    if (!SerializeCoop(Stream, Topic, Next) || Data.Num() > MaxCoopBytes) return false;

    // 首次只能插入版本一。后续只允许精确的前一版本推进一次，旧请求不能重建缺失记录。
    return CommitChange(Seed, Slot, Record, [&]
    {
        FSQLitePreparedStatement Query;
        const TCHAR* Sql = Next.Revision == 1 ?
            TEXT("INSERT INTO Coop(topic,revision,crc,data) VALUES(?1,?2,?3,?4)") :
            TEXT("UPDATE Coop SET revision=?2,crc=?3,data=?4 WHERE topic=?1 AND revision=?2-1");
        const bool bSaved = Query.Create(Database, Sql, ESQLitePreparedStatementFlags::None) &&
            Query.SetBindingValueByIndex(1, int32(Topic)) && Query.SetBindingValueByIndex(2, Next.Revision) &&
            Query.SetBindingValueByIndex(3, int32(FCrc::MemCrc32(Data.GetData(), Data.Num()))) &&
            Query.SetBindingValueByIndex(4, TConstArrayView<uint8>(Data), false) && Query.Execute();
        if (!Record) return bSaved;
        if (!bSaved || !ChangedOne()) return false;
        FString Materials;
        for (int32 I = 0; I < GH::Inventory::MaterialCount(); ++I)
            if (Effect.Materials[I]) Materials += FString::Printf(TEXT("%d=%d "), I, Effect.Materials[I]);
        FSQLitePreparedStatement Ledger;
        return Ledger.Create(Database,
            TEXT("INSERT INTO CoopLedger(topic,revision,player,planet,action,at_sec,coins,materials) VALUES(?1,?2,?3,?4,?5,?6,?7,?8)"),
            ESQLitePreparedStatementFlags::None) &&
            Ledger.SetBindingValueByIndex(1, int32(Topic)) && Ledger.SetBindingValueByIndex(2, Next.Revision) &&
            Ledger.SetBindingValueByIndex(3, Context.Me) && Ledger.SetBindingValueByIndex(4, Context.Planet) &&
            Ledger.SetBindingValueByIndex(5, int32(Context.Action)) && Ledger.SetBindingValueByIndex(6, Context.Now) &&
            Ledger.SetBindingValueByIndex(7, Effect.Coins) && Ledger.SetBindingValueByIndex(8, Materials) && Ledger.Execute();
    });
}
