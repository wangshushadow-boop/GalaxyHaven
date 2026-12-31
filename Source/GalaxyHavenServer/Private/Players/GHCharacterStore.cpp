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

    // 同一银河由主库独占锁串行启动。两份文件都不存在才允许创建新的存档标识。
    bool BeginSavePair(FSQLiteDatabase& Main, FSQLiteDatabase& Expiry, const FString& File, uint32 Seed, bool& bInitialize)
    {
        using Mode = ESQLiteDatabaseOpenMode;
        using EStep = ESQLitePreparedStatementStepResult;
        constexpr auto Flags = ESQLitePreparedStatementFlags::None;
        const FString Log = File + TEXT(".expiry");
        const bool bNew = !FPaths::FileExists(File);
        if (bNew ? FPaths::FileExists(Log) : IFileManager::Get().FileSize(*File) <= 0) return false;
        FSQLitePreparedStatement Query;
        if (!Main.Open(*File, bNew ? Mode::ReadWriteCreate : Mode::ReadWrite) ||
            !Query.Create(Main, TEXT("PRAGMA locking_mode=EXCLUSIVE"), Flags) ||
            Query.Step(nullptr) != EStep::Row || !Query.Destroy() ||
            !Main.Execute(TEXT("PRAGMA synchronous=FULL"))) return false;

        // 首次建库先持久化标识，ready 随业务表一同提交。初始化中断只能接着创建同一对库。
        if (bNew && (!Query.Create(Main, TEXT("CREATE TABLE SavePair AS SELECT ?1 AS seed,hex(randomblob(16)) AS id,0 AS ready"), Flags) ||
            !Query.SetBindingValueByIndex(1, int64(Seed)) || !Query.Execute() || !Query.Destroy())) return false;
        FString Id;
        int32 Ready = 0;
        if (!Main.Execute(TEXT("BEGIN EXCLUSIVE")) ||
            !Query.Create(Main, TEXT("SELECT id,ready FROM SavePair WHERE seed=?1 AND length(id)=32 AND ")
                TEXT("(ready=1 OR (ready=0 AND NOT EXISTS(SELECT 1 FROM sqlite_master WHERE name<>'SavePair')))"), Flags) ||
            !Query.SetBindingValueByIndex(1, int64(Seed)) || Query.Step(nullptr) != EStep::Row ||
            !Query.GetColumnValueByIndex(0, Id) || !Query.GetColumnValueByIndex(1, Ready) ||
            Query.Step(nullptr) != EStep::Done || !Query.Destroy()) return false;

        bInitialize = !Ready;
        if ((Ready && IFileManager::Get().FileSize(*Log) <= 0) ||
            !Expiry.Open(*Log, Ready ? Mode::ReadWrite : Mode::ReadWriteCreate) ||
            !Expiry.Execute(TEXT("PRAGMA synchronous=FULL"))) return false;
        if (bInitialize)
        {
            if (!Query.Create(Expiry, TEXT("SELECT 1 FROM sqlite_master LIMIT 1"), Flags)) return false;
            const auto Existing = Query.Step(nullptr);
            if ((Existing != EStep::Done && Existing != EStep::Row) || !Query.Destroy()) return false;
            if (Existing == EStep::Done && (!Query.Create(Expiry, TEXT("CREATE TABLE SavePair AS SELECT ?1 AS id"), Flags) ||
                !Query.SetBindingValueByIndex(1, Id) || !Query.Execute() || !Query.Destroy())) return false;
            if (!Main.Execute(TEXT("UPDATE SavePair SET ready=1"))) return false;
        }
        else if (!Main.Execute(TEXT("SELECT 1 FROM Characters,FarmLedger,Homes,Market,Calendar LIMIT 0"))) return false;

        return Query.Create(Expiry, TEXT("SELECT 1 FROM SavePair WHERE id=?1"), Flags) &&
            Query.SetBindingValueByIndex(1, Id) && Query.Step(nullptr) == EStep::Row &&
            Query.Step(nullptr) == EStep::Done && Query.Destroy() &&
            (Ready ? Expiry.Execute(TEXT("SELECT revision,until FROM HomeExpiry LIMIT 0")) :
                Expiry.Execute(TEXT("CREATE TABLE IF NOT EXISTS HomeExpiry(id TEXT PRIMARY KEY,")
                    TEXT("revision INTEGER NOT NULL CHECK(revision>0),until INTEGER NOT NULL CHECK(until>0)) WITHOUT ROWID")));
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
    return OpenFiles(Dir, Seed);
}

bool FGHCharacterStore::OpenFiles(const FString& Dir, uint32 Seed)
{
    const FString File = Dir / FString::Printf(TEXT("%u.sqlite"), Seed);
    bool bInitialize = false, bInterrupted = false;
    if (!IFileManager::Get().MakeDirectory(*Dir, true) || !BeginSavePair(Database, Expiries, File, Seed, bInitialize) ||
        !OpenCoop(bInitialize) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Characters (name TEXT PRIMARY KEY, version INTEGER NOT NULL, crc INTEGER NOT NULL, data BLOB NOT NULL)")) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS FarmLedger(player TEXT NOT NULL,planet TEXT NOT NULL,")
            TEXT("revision INTEGER NOT NULL,seq INTEGER NOT NULL,action TEXT NOT NULL,at_sec INTEGER NOT NULL,")
            TEXT("batch INTEGER NOT NULL,input INTEGER NOT NULL,output INTEGER NOT NULL,cost INTEGER NOT NULL,")
            TEXT("recovery INTEGER NOT NULL,PRIMARY KEY(player,planet,revision,seq)) WITHOUT ROWID")) ||
        !Calendar.Start(Database, bInterrupted) ||
        !CreateHomes(bInterrupted) || !CreateMarket(bInterrupted) || !Database.Execute(TEXT("COMMIT")))
    {
        if (Expiries.IsValid()) Expiries.Close();
        if (Database.IsValid()) Database.Close();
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

    const FString Dir = FPaths::ProjectSavedDir() / TEXT("Automation") / FGuid::NewGuid().ToString();
    auto& Files = IFileManager::Get();
    ON_SCOPE_EXIT { Files.DeleteDirectory(*Dir, false, true); };
    const auto Open = [&Dir](uint32 Seed)
    {
        FGHCharacterStore Store(TEXT("pilot+guest"));
        return Store.OpenFiles(Dir, Seed) && Store.Close();
    };
    {
        FGHCharacterStore Store(TEXT("pilot+guest"));
        if (!Store.OpenFiles(Dir, 8)) return false;
        Store.MarkFinalSaveFailed();
        TestFalse(TEXT("时钟写入成功不能抵消离线保存失败"), Store.Close());
        TestTrue(TEXT("上次关服失败不影响新会话"), Open(8));
    }
    if (!TestTrue(TEXT("新建和重开配对存档"), Open(1) && Open(2) && Open(1))) return false;
    {
        FGHCharacterStore First(TEXT("pilot+guest"));
        bool bInitialize = false;
        if (!BeginSavePair(First.Database, First.Expiries, Dir / TEXT("3.sqlite"), 3, bInitialize) ||
            !bInitialize || !First.OpenCoop(bInitialize) || !First.Database.Execute(TEXT("ROLLBACK"))) return false;
        First.Expiries.Close();
        First.Database.Close();
    }
    TestTrue(TEXT("首次建库中断后可继续初始化"), Open(3));
    uint32 Seed = 3;
    for (const auto* Table : {TEXT("Coop"), TEXT("CoopLedger"), TEXT("GuildLedger"), TEXT("CoopRecovery")})
    {
        const FString File = Dir / FString::Printf(TEXT("%u.sqlite"), ++Seed);
        const FString Path = FCString::Strcmp(Table, TEXT("CoopRecovery")) == 0 ? File + TEXT(".expiry") : File;
        FSQLiteDatabase Db;
        if (!Open(Seed) || !Db.Open(*Path, ESQLiteDatabaseOpenMode::ReadWrite) ||
            !Db.Execute(*FString::Printf(TEXT("DROP TABLE %s"), Table))) return false;
        Db.Close();
        TestFalse(*FString::Printf(TEXT("已启用的存档缺少 %s 时拒绝加载"), Table), Open(Seed));
    }
    const FString Main = Dir / TEXT("1.sqlite"), Log = Main + TEXT(".expiry");
    const FString Other = Dir / TEXT("2.sqlite.expiry");
    if (!Files.Delete(*Log)) return false;
    TestFalse(TEXT("到期库丢失时拒绝加载"), Open(1));
    if (!Files.Move(*Log, *Other)) return false;
    TestFalse(TEXT("混入另一银河的到期库时拒绝加载"), Open(1));
    if (!Files.Delete(*Main)) return false;
    TestTrue(TEXT("主库丢失时禁止创建空档"), !Open(1) && !FPaths::FileExists(Main));
    TUniquePtr<FArchive> Empty(Files.CreateFileWriter(*Main));
    TestTrue(TEXT("主库截断时保留现场"), Empty && Empty->Close() && !Open(1) && Files.FileSize(*Main) == 0);
    return true;
}
#endif
