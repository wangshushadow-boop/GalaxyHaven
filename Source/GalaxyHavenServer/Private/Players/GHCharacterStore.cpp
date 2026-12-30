#include "Players/GHCharacterStore.h"
#include "Players/GHCharacterRecord.h"
#include "HAL/FileManager.h"
#include "Misc/Crc.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "SQLitePreparedStatement.h"

namespace
{
    constexpr int32 SaveVersion = 1;
    constexpr int32 MaxRecordBytes = 16 * 1024 * 1024;

    void SerializeCharacter(FArchive& Stream, FGHCharacterRecord& Record)
    {
        FObjectAndNameAsStringProxyArchive Archive(Stream, false);
        Archive.ArNoDelta = true;
        FGHCharacterRecord::StaticStruct()->SerializeItem(Archive, &Record, nullptr);
        if (Archive.IsError()) Stream.SetError();
    }
}

FGHCharacterStore::FGHCharacterStore(const FString& Names)
{
    Names.ParseIntoArray(Players, TEXT("+"), false);
    TSet<FString> Unique;
    for (const auto& Name : Players)
    {
        if (Name.IsEmpty() || Name.Len() > 32 || Unique.Contains(Name))
        {
            Players.Reset();
            return;
        }
        Unique.Add(Name);
    }
}

bool FGHCharacterStore::Open(uint32 Seed)
{
    if (Galaxy) return *Galaxy == Seed;
    FString Dir = FPaths::ProjectSavedDir() / TEXT("Characters");
#if WITH_DEV_AUTOMATION_TESTS
    FString Run;
    if (FParse::Value(FCommandLine::Get(), TEXT("GHSaveTest="), Run))
    {
        FGuid Id;
        if (!FGuid::ParseExact(Run, EGuidFormats::Digits, Id)) return false;
        Dir = FPaths::ProjectSavedDir() / TEXT("Automation") / Run;
    }
#endif
    const FString File = Dir / FString::Printf(TEXT("%u.sqlite"), Seed);
    if (!IFileManager::Get().MakeDirectory(*Dir, true) ||
        !Database.Open(*File, ESQLiteDatabaseOpenMode::ReadWriteCreate)) return false;
    // 一个星系同时只允许一个写入进程，避免两服各自从旧余额开始结算。
    FSQLitePreparedStatement Lock;
    if (!Lock.Create(Database, TEXT("PRAGMA locking_mode=EXCLUSIVE"), ESQLitePreparedStatementFlags::None) ||
        Lock.Step(nullptr) != ESQLitePreparedStatementStepResult::Row || !Lock.Destroy() ||
        !Database.Execute(TEXT("PRAGMA synchronous=FULL")) ||
        !Database.Execute(TEXT("BEGIN EXCLUSIVE")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Characters (name TEXT PRIMARY KEY, version INTEGER NOT NULL, crc INTEGER NOT NULL, data BLOB NOT NULL)")) ||
        !Database.Execute(TEXT("COMMIT")))
    {
        if (Lock.IsValid()) Lock.Destroy();
        Database.Close();
        return false;
    }
    Galaxy = Seed;
    return true;
}

bool FGHCharacterStore::Read(uint32 Seed, int32 Slot, FGHCharacterRecord& Out)
{
    if (!Players.IsValidIndex(Slot) || !Open(Seed)) return false;
    FSQLitePreparedStatement Query;
    if (!Query.Create(Database, TEXT("SELECT version,crc,data FROM Characters WHERE name=?1"), ESQLitePreparedStatementFlags::None) ||
        !Query.SetBindingValueByIndex(1, Players[Slot])) return false;
    const auto Result = Query.Step(nullptr);
    if (Result == ESQLitePreparedStatementStepResult::Done) return true; // 仅查无记录时发放开局物资。
    int32 Version = 0, CRC = 0;
    TArray<uint8> Data;
    if (Result != ESQLitePreparedStatementStepResult::Row ||
        !Query.GetColumnValueByIndex(0, Version) || Version != SaveVersion ||
        !Query.GetColumnValueByIndex(1, CRC) || !Query.GetColumnValueByIndex(2, Data) ||
        Data.IsEmpty() || Data.Num() > MaxRecordBytes || uint32(CRC) != FCrc::MemCrc32(Data.GetData(), Data.Num())) return false;
    FMemoryReader Stream(Data, true);
    SerializeCharacter(Stream, Out);
    return !Stream.IsError() && Stream.AtEnd() && Out.Valid();
}

bool FGHCharacterStore::Write(uint32 Seed, int32 Slot, FGHCharacterRecord Record)
{
    if (!Players.IsValidIndex(Slot) || !Galaxy || *Galaxy != Seed || !Record.Valid()) return false;
    TArray<uint8> Data;
    FMemoryWriter Stream(Data, true);
    SerializeCharacter(Stream, Record);
    if (Stream.IsError() || Data.IsEmpty() || Data.Num() > MaxRecordBytes) return false;
    // 单行单语句即事务。背包、运单、工单和钱包不能分开覆盖。
    FSQLitePreparedStatement Save;
    return Save.Create(Database, TEXT("INSERT INTO Characters VALUES(?1,?2,?3,?4) ON CONFLICT(name) DO UPDATE SET version=excluded.version,crc=excluded.crc,data=excluded.data"), ESQLitePreparedStatementFlags::None) &&
        Save.SetBindingValueByIndex(1, Players[Slot]) && Save.SetBindingValueByIndex(2, SaveVersion) &&
        Save.SetBindingValueByIndex(3, int32(FCrc::MemCrc32(Data.GetData(), Data.Num()))) &&
        Save.SetBindingValueByIndex(4, TConstArrayView<uint8>(Data), false) && Save.Execute();
}
