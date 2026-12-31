#include "Players/GHCharacterStore.h"
#include "Players/GHCharacterRecord.h"
#include "Planet/GHPlanetCatalog.h"
#include "SQLitePreparedStatement.h"
#include "Misc/Crc.h"

namespace
{
    using namespace GH::Home;
    constexpr auto Prepare = ESQLitePreparedStatementFlags::None;
    using Step = ESQLitePreparedStatementStepResult;

    bool ReadSite(FSQLiteDatabase& Database, FDeed& Site)
    {
        FSQLitePreparedStatement Query;
        if (!Query.Create(Database, TEXT("SELECT revision,owner,guest,access,template,until,sealed,gate,frozen FROM Homes WHERE id=?1"), Prepare) ||
            !Query.SetBindingValueByIndex(1, Site.Id)) return false;
        const auto Result = Query.Step(nullptr);
        if (Result == Step::Done) return true;
        int32 Access = 0, Sealed = 0, Frozen = 0;
        if (Result != Step::Row || !Query.GetColumnValueByIndex(0, Site.Revision) ||
            !Query.GetColumnValueByIndex(1, Site.Owner) || !Query.GetColumnValueByIndex(2, Site.Guest) ||
            !Query.GetColumnValueByIndex(3, Access) || !Query.GetColumnValueByIndex(4, Site.TemplateId) ||
            !Query.GetColumnValueByIndex(5, Site.Until) || !Query.GetColumnValueByIndex(6, Sealed) ||
            !Query.GetColumnValueByIndex(7, Site.Gate) || !Query.GetColumnValueByIndex(8, Frozen) ||
            Site.Revision <= 0 || Site.Until < 0 || Sealed < 0 || Sealed > 1 ||
            Access < 0 || Access > int32(EGHHomeAccess::Builder)) return false;
        Site.bSealed = Sealed != 0;
        Site.bFrozen = Frozen != 0;
        if (Site.bSealed && (!Site.Until || Access || !Site.Gate.IsEmpty())) return false;
        Site.Access = EGHHomeAccess(Access);
        if (Site.Owner.IsEmpty()) return !Site.Until && !Access && Site.Guest.IsEmpty() && Site.TemplateId.IsEmpty() && Site.Gate.IsEmpty();
        return Site.Guest != Site.Owner && Site.Guest.IsEmpty() == !Access && !Site.TemplateId.IsEmpty();
    }

    // 每个星位只保留最近一次自然到期的原产权版本。回收再出租后版本只增不减。
    bool ReadExpiry(FSQLiteDatabase& Expiries, const FString& Id, int64& Revision, int64& Until)
    {
        FSQLitePreparedStatement Query;
        if (!Query.Create(Expiries, TEXT("SELECT revision,until FROM HomeExpiry WHERE id=?1"), Prepare) ||
            !Query.SetBindingValueByIndex(1, Id)) return false;
        const auto Result = Query.Step(nullptr);
        if (Result == Step::Done) return true;
        return Result == Step::Row && Query.GetColumnValueByIndex(0, Revision) && Revision > 0 &&
            Query.GetColumnValueByIndex(1, Until) && Until > 0;
    }

    bool RecordExpiry(FSQLiteDatabase& Expiries, const FDeed& Site)
    {
        FSQLitePreparedStatement Save;
        return Save.Create(Expiries,
            TEXT("INSERT INTO HomeExpiry(id,revision,until) VALUES(?1,?2,?3) ")
            TEXT("ON CONFLICT(id) DO UPDATE SET revision=?2,until=?3 WHERE revision<?2"), Prepare) &&
            Save.SetBindingValueByIndex(1, Site.Id) && Save.SetBindingValueByIndex(2, Site.Revision - 1) &&
            Save.SetBindingValueByIndex(3, Site.Until) && Save.Execute();
    }

    bool NotExpired(FSQLiteDatabase& Expiries, const FString& Id, int64 Revision)
    {
        int64 ExpiredRevision = 0, Until = 0;
        return ReadExpiry(Expiries, Id, ExpiredRevision, Until) && ExpiredRevision < Revision;
    }

    bool StoreChange(FSQLiteDatabase& Database, const FCommit& Change, int64 Now)
    {
        const auto& Site = Change.Site;
        FSQLitePreparedStatement Save;
        if (Change.World && !Change.bAcquire)
        {
            if (!Save.Create(Database, TEXT("UPDATE Homes SET world=?3,crc=?4 WHERE id=?1 AND revision=?2 AND owner<>''"), Prepare))
                return false;
        }
        else
        {
            // 仅封存行可清空，封存行也只能清空。重租保留递增版本，旧请求不能跨租约生效。
            if (!Save.Create(Database,
                TEXT("INSERT INTO Homes(id,revision,owner,guest,access,template,until,world,crc,sealed,gate) ")
                TEXT("SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11 WHERE (?2=1 AND ?8 IS NOT NULL) OR EXISTS(")
                TEXT("SELECT 1 FROM Homes WHERE id=?1 AND revision=?2-1 AND (owner='')=(?8 IS NOT NULL)) ")
                TEXT("ON CONFLICT(id) DO UPDATE SET revision=?2,owner=?3,guest=?4,access=?5,template=?6,until=?7,sealed=?10,gate=?11,frozen=0,")
                TEXT("world=CASE WHEN ?3<>'' THEN COALESCE(?8,world) END,crc=CASE WHEN ?3<>'' THEN COALESCE(?9,crc) END ")
                TEXT("WHERE revision=?2-1 AND sealed=(?3='') AND (sealed=1 OR until=0 OR ")
                TEXT("(?10=1 AND ?7=until) OR (until>?12 AND (frozen=0 OR ?10=1)))"), Prepare) ||
                !Save.SetBindingValueByIndex(3, Site.Owner) || !Save.SetBindingValueByIndex(4, Site.Guest) ||
                !Save.SetBindingValueByIndex(5, int32(Site.Access)) || !Save.SetBindingValueByIndex(6, Site.TemplateId) ||
                !Save.SetBindingValueByIndex(7, Site.Until) || !Save.SetBindingValueByIndex(10, int32(Site.bSealed)) ||
                !Save.SetBindingValueByIndex(11, Site.Gate) || !Save.SetBindingValueByIndex(12, Now) || Now <= 0) return false;
        }
        if (!Save.SetBindingValueByIndex(1, Site.Id) || !Save.SetBindingValueByIndex(2, Site.Revision)) return false;
        if (Change.World)
        {
            const auto& Bytes = *Change.World;
            const int32 Index = Change.bAcquire ? 8 : 3;
            if (Bytes.IsEmpty() || Site.Owner.IsEmpty() ||
                !Save.SetBindingValueByIndex(Index, TConstArrayView<uint8>(Bytes), false) ||
                !Save.SetBindingValueByIndex(Index + 1, int32(FCrc::MemCrc32(Bytes.GetData(), Bytes.Num())))) return false;
        }
        return Save.Execute();
    }
}

bool FGHCharacterStore::OpenHomeExpiry(const FString& File)
{
    // 主库独占锁也保护同一银河的到期记录。已建产权表的存档不能用空日志代替丢失的记录。
    FSQLitePreparedStatement Query;
    if (!Query.Create(Database, TEXT("SELECT 1 FROM sqlite_master WHERE type='table' AND name='Homes'"), Prepare))
        return false;
    const auto Result = Query.Step(nullptr);
    if (Result != Step::Row && Result != Step::Done) return false;
    const bool bNew = Result == Step::Done;
    using Mode = ESQLiteDatabaseOpenMode;
    const FString Path = File + TEXT(".expiry");
    return Expiries.Open(*Path, bNew ? Mode::ReadWriteCreate : Mode::ReadWrite) &&
        Expiries.Execute(TEXT("PRAGMA synchronous=FULL")) &&
        (bNew ? Expiries.Execute(TEXT("CREATE TABLE IF NOT EXISTS HomeExpiry(id TEXT PRIMARY KEY,")
            TEXT("revision INTEGER NOT NULL CHECK(revision>0),until INTEGER NOT NULL CHECK(until>0)) WITHOUT ROWID")) :
            Expiries.Execute(TEXT("SELECT revision,until FROM HomeExpiry LIMIT 0")));
}

// 整机异常重启且无法核实时，只冻结旧租约。永久产权和已封存家园不受影响。
bool FGHCharacterStore::CreateHomes(bool bInterrupted)
{
    return Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Homes(id TEXT PRIMARY KEY,revision INTEGER NOT NULL,")
        TEXT("owner TEXT NOT NULL,guest TEXT NOT NULL,access INTEGER NOT NULL,template TEXT NOT NULL,")
        TEXT("until INTEGER NOT NULL,world BLOB,crc INTEGER,sealed INTEGER NOT NULL,gate TEXT NOT NULL,")
        TEXT("frozen INTEGER NOT NULL DEFAULT 0 CHECK(frozen=0 OR (frozen=1 AND until>0 AND sealed=0)),")
        TEXT("CHECK(owner<>'' OR (guest='' AND access=0 AND template='' AND until=0 AND gate='')),CHECK(")
        TEXT("sealed=0 OR (sealed=1 AND owner<>'' AND until>0 AND guest='' AND access=0 AND gate='')))")) &&
        Database.Execute(TEXT("SELECT frozen FROM Homes LIMIT 0")) &&
        (!bInterrupted || Database.Execute(TEXT("UPDATE Homes SET frozen=1 WHERE sealed=0 AND until>0")));
}

bool FGHCharacterStore::LoadHomes(uint32 Seed, GH::Home::FRegistry& Out)
{
    if (Players.IsEmpty() || !Open(Seed)) return false;
    GH::Home::FRegistry Registry;
    Registry.Names = Players;
    for (const auto& Definition : GetDefault<UGHPlanetCatalog>()->Planets)
    {
        if (Definition.Role != EGHPlanetRole::Home) continue;
        auto& Site = Registry.Sites.AddDefaulted_GetRef();
        Site.Id = Definition.Id;
        int64 Revision = 0, Until = 0;
        if (!ReadSite(Database, Site) || !ReadExpiry(Expiries, Site.Id, Revision, Until)) return false;
        if (Revision > Site.Revision) return false;
        if (Revision && Revision == Site.Revision && !Site.bSealed)
        {
            if (Until != Site.Until) return false;
            Site.bSealPending = true;
        }
    }
    Out = MoveTemp(Registry);
    return true;
}

// 先独立提交到期事实。即使随后主库拒写或进程中断，重启也先冻结原租约再重试。
bool FGHCharacterStore::SealHome(const GH::Home::FDeed& Site)
{
    if (!Galaxy || !Site.bSealed || Site.Revision <= 1 || Site.Until <= 0) return false;
    const bool bRecorded = RecordExpiry(Expiries, Site);
    const bool bSealed = StoreChange(Database, GH::Home::FCommit{Site}, Site.Until) && ChangedOne();
    if (!bRecorded && !bSealed)
        UE_LOG(LogTemp, Error, TEXT("家园 %s 到期写入失败，访问已冻结，等待重试"), *Site.Id);
    return bSealed;
}

bool FGHCharacterStore::ReadWorld(uint32 Seed, const GH::Home::FDeed& Site, TArray<uint8>& Out)
{
    FSQLitePreparedStatement Query;
    int32 CRC = 0;
    const int64 Now = ServerSeconds();
    if (!Galaxy || *Galaxy != Seed || !Now || Site.Owner.IsEmpty() || Site.bFrozen || Site.Expired(Now) ||
        !NotExpired(Expiries, Site.Id, Site.Revision) ||
        !Query.Create(Database, TEXT("SELECT crc,world FROM Homes WHERE id=?1 AND revision=?2 AND owner=?3 AND sealed=0 AND frozen=0"), Prepare) ||
        !Query.SetBindingValueByIndex(1, Site.Id) || !Query.SetBindingValueByIndex(2, Site.Revision) ||
        !Query.SetBindingValueByIndex(3, Site.Owner) || Query.Step(nullptr) != Step::Row) return false;
    return Query.GetColumnValueByIndex(0, CRC) && Query.GetColumnValueByIndex(1, Out) &&
        !Out.IsEmpty() && uint32(CRC) == FCrc::MemCrc32(Out.GetData(), Out.Num());
}

bool FGHCharacterStore::CommitHome(uint32 Seed, int32 Slot, FGHCharacterRecord& Record, const GH::Home::FCommit& Change)
{
    // 撤离快照可以继续保存。过期前的续租、转购和授权请求不能覆盖待封存的产权。
    const auto& Site = Change.Site;
    if (!Galaxy || *Galaxy != Seed || Site.Revision <= 0) return false;
    if (!Change.World && !Site.Owner.IsEmpty() && !NotExpired(Expiries, Site.Id, Site.Revision - 1)) return false;
    return CommitChange(Seed, Slot, &Record, [&]{ return StoreChange(Database, Change, ServerSeconds()); });
}
