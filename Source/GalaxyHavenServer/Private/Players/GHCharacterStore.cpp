#include "Players/GHCharacterStore.h"
#include "Players/GHCharacterRecord.h"
#include "Inventory/GHItemCatalog.h"
#include "HAL/FileManager.h"
#include "Misc/Crc.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "SQLitePreparedStatement.h"

namespace
{
    constexpr int32 SaveVersion = 9;
    constexpr int32 MaxRecordBytes = 16 * 1024 * 1024;

    // 正式角色只接受名单和主星入口。即使绕过启动器，开发预设、物资注入和自动化也不能打开正式库。
    bool AllowLiveSave(const TCHAR* Command)
    {
        TArray<FString> Tokens, Switches;
        FCommandLine::Parse(Command, Tokens, Switches);
        for (const auto& Arg : Switches)
        {
            if (Arg.StartsWith(TEXT("GHCharacters=")) || Arg == TEXT("GHPlanet=C")) continue;
            if (Arg.StartsWith(TEXT("GH")) || Arg.StartsWith(TEXT("Automation")) ||
                (Arg.StartsWith(TEXT("ExecCmds=")) && Arg.Contains(TEXT("Automation")))) return false;
        }
        return true;
    }
}

bool FGHCharacterStore::SerializeRecord(FArchive& Stream, UScriptStruct* Type, void* Data)
{
    int32 Schema = GH::Pack::ItemIndexVersion();
    Stream << Schema;
    if (Stream.IsError() || !Schema || Schema != GH::Pack::ItemIndexVersion()) return false;
    FObjectAndNameAsStringProxyArchive Archive(Stream, false);
    Archive.ArNoDelta = true;
    Type->SerializeItem(Archive, Data, nullptr);
    return !Archive.IsError() && !Stream.IsError();
}

FGHCharacterStore::FGHCharacterStore(const FString& Names)
{
    Names.ToLower().ParseIntoArray(Players, TEXT("+"), false);
    TSet<FString> Unique;
    for (const auto& Name : Players)
    {
        bool bValid = !Name.IsEmpty() && Name.Len() <= 32 && !Unique.Contains(Name);
        for (TCHAR C : Name)
            bValid &= (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_' || C == '-';
        if (!bValid)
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
    else
#endif
    if (!AllowLiveSave(FCommandLine::Get())) return false;
    const FString File = Dir / FString::Printf(TEXT("%u.sqlite"), Seed);
    if (!IFileManager::Get().MakeDirectory(*Dir, true) ||
        !Database.Open(*File, ESQLiteDatabaseOpenMode::ReadWriteCreate)) return false;
    // 一个星系同时只允许一个写入进程，避免两服各自从旧余额开始结算。
    FSQLitePreparedStatement Lock;
    bool bInterrupted = false;
    if (!Lock.Create(Database, TEXT("PRAGMA locking_mode=EXCLUSIVE"), ESQLitePreparedStatementFlags::None) ||
        Lock.Step(nullptr) != ESQLitePreparedStatementStepResult::Row || !Lock.Destroy() ||
        !Database.Execute(TEXT("PRAGMA synchronous=FULL")) ||
        !Database.Execute(TEXT("BEGIN EXCLUSIVE")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Characters (name TEXT PRIMARY KEY, version INTEGER NOT NULL, crc INTEGER NOT NULL, data BLOB NOT NULL)")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS FarmLedger(player TEXT NOT NULL,planet TEXT NOT NULL,")
            TEXT("revision INTEGER NOT NULL,seq INTEGER NOT NULL,action TEXT NOT NULL,at_sec INTEGER NOT NULL,")
            TEXT("batch INTEGER NOT NULL,input INTEGER NOT NULL,output INTEGER NOT NULL,cost INTEGER NOT NULL,")
            TEXT("recovery INTEGER NOT NULL,PRIMARY KEY(player,planet,revision,seq)) WITHOUT ROWID")) ||
        !OpenHomeExpiry(File) || !Calendar.Start(Database, bInterrupted) ||
        !CreateHomes(bInterrupted) || !CreateMarket(bInterrupted) || !Database.Execute(TEXT("COMMIT")))
    {
        if (Lock.IsValid()) Lock.Destroy();
        if (Expiries.IsValid()) Expiries.Close();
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
    return SerializeRecord(Stream, FGHCharacterRecord::StaticStruct(), &Out) && Stream.AtEnd() &&
        Out.Bag.Layout.RestoreCapacity() && Out.Valid();
}

bool FGHCharacterStore::Write(uint32 Seed, int32 Slot, FGHCharacterRecord Record)
{
    if (!Record.FarmEvents.IsEmpty()) return CommitChange(Seed, Slot, &Record);
    return Players.IsValidIndex(Slot) && Galaxy && *Galaxy == Seed && Record.Valid() && WriteRow(Slot, Record);
}

bool FGHCharacterStore::ChangedOne()
{
    int32 Changed = 0;
    FSQLitePreparedStatement Count;
    return Count.Create(Database, TEXT("SELECT changes()"), ESQLitePreparedStatementFlags::None) &&
        Count.Step(nullptr) == ESQLitePreparedStatementStepResult::Row &&
        Count.GetColumnValueByIndex(0, Changed) && Changed == 1;
}

// 每次条件写入必须恰好改变一行。纯协作进度没有人物快照，也遵守同一事务边界。
bool FGHCharacterStore::CommitChange(uint32 Seed, int32 Slot, FGHCharacterRecord* Record, TFunction<bool()> Change)
{
    if (!Galaxy || *Galaxy != Seed || (Record ? !Players.IsValidIndex(Slot) || !Record->Valid() : !Change) ||
        !Database.Execute(TEXT("BEGIN IMMEDIATE"))) return false;
    bool bCommitted = false;
    ON_SCOPE_EXIT { if (!bCommitted) Database.Execute(TEXT("ROLLBACK")); };
    if (Change && (!Change() || !ChangedOne())) return false;
    if (Record && !Record->FarmEvents.IsEmpty() && !WriteFarmEvents(Slot, *Record)) return false;
    bCommitted = (!Record || WriteRow(Slot, *Record)) && Database.Execute(TEXT("COMMIT"));
    return bCommitted;
}

bool FGHCharacterStore::WriteRow(int32 Slot, FGHCharacterRecord& Record)
{
    TArray<uint8> Data;
    FMemoryWriter Stream(Data, true);
    if (!SerializeRecord(Stream, FGHCharacterRecord::StaticStruct(), &Record) ||
        Data.IsEmpty() || Data.Num() > MaxRecordBytes) return false;
    // 单行单语句即事务。背包、运单、工单和钱包不能分开覆盖。
    FSQLitePreparedStatement Save;
    return Save.Create(Database, TEXT("INSERT INTO Characters VALUES(?1,?2,?3,?4) ON CONFLICT(name) DO UPDATE SET version=excluded.version,crc=excluded.crc,data=excluded.data"), ESQLitePreparedStatementFlags::None) &&
        Save.SetBindingValueByIndex(1, Players[Slot]) && Save.SetBindingValueByIndex(2, SaveVersion) &&
        Save.SetBindingValueByIndex(3, int32(FCrc::MemCrc32(Data.GetData(), Data.Num()))) &&
        Save.SetBindingValueByIndex(4, TConstArrayView<uint8>(Data), false) && Save.Execute();
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSaveIsolation, "GalaxyHaven.Server.SaveIsolation",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSaveIsolation::RunTest(const FString&)
{
    const FString Base = TEXT("-server -port=7777 -GHCharacters=pilot+guest -GHPlanet=C ");
    TestTrue(TEXT("正式主星"), AllowLiveSave(*Base));
    for (const auto* Flag : {TEXT("-GHDebugTools"), TEXT("-GHAllItems"), TEXT("-GHCombatTraining"),
        TEXT("-GHTestHome"), TEXT("-GHPlanet=A1"), TEXT("-GHPlanetDiameter=202"), TEXT("-ExecCmds=Automation")})
        TestFalse(Flag, AllowLiveSave(*(Base + Flag)));
    return true;
}
#endif
