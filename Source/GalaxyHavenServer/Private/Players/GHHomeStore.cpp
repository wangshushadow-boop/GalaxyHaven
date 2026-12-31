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
        if (!Query.Create(Database, TEXT("SELECT revision,owner,guest,access,template,until,sealed FROM Homes WHERE id=?1"), Prepare) ||
            !Query.SetBindingValueByIndex(1, Site.Id)) return false;
        const auto Result = Query.Step(nullptr);
        if (Result == Step::Done) return true;
        int32 Access = 0, Sealed = 0;
        if (Result != Step::Row || !Query.GetColumnValueByIndex(0, Site.Revision) ||
            !Query.GetColumnValueByIndex(1, Site.Owner) || !Query.GetColumnValueByIndex(2, Site.Guest) ||
            !Query.GetColumnValueByIndex(3, Access) || !Query.GetColumnValueByIndex(4, Site.TemplateId) ||
            !Query.GetColumnValueByIndex(5, Site.Until) || !Query.GetColumnValueByIndex(6, Sealed) ||
            Site.Revision <= 0 || Site.Until < 0 || Sealed < 0 || Sealed > 1 ||
            Access < 0 || Access > int32(EGHHomeAccess::Builder)) return false;
        Site.bSealed = Sealed != 0;
        if (Site.bSealed && (!Site.Until || Access)) return false;
        Site.Access = EGHHomeAccess(Access);
        if (Site.Owner.IsEmpty()) return !Site.Until && !Access && Site.Guest.IsEmpty() && Site.TemplateId.IsEmpty();
        return Site.Guest != Site.Owner && Site.Guest.IsEmpty() == !Access && !Site.TemplateId.IsEmpty();
    }

    bool StoreChange(FSQLiteDatabase& Database, const FCommit& Change)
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
                TEXT("INSERT INTO Homes(id,revision,owner,guest,access,template,until,world,crc,sealed) ")
                TEXT("SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?9,?10 WHERE (?2=1 AND ?8 IS NOT NULL) OR EXISTS(")
                TEXT("SELECT 1 FROM Homes WHERE id=?1 AND revision=?2-1 AND (owner='')=(?8 IS NOT NULL)) ")
                TEXT("ON CONFLICT(id) DO UPDATE SET revision=?2,owner=?3,guest=?4,access=?5,template=?6,until=?7,sealed=?10,")
                TEXT("world=CASE WHEN ?3<>'' THEN COALESCE(?8,world) END,crc=CASE WHEN ?3<>'' THEN COALESCE(?9,crc) END ")
                TEXT("WHERE revision=?2-1 AND sealed=(?3='')"), Prepare) ||
                !Save.SetBindingValueByIndex(3, Site.Owner) || !Save.SetBindingValueByIndex(4, Site.Guest) ||
                !Save.SetBindingValueByIndex(5, int32(Site.Access)) || !Save.SetBindingValueByIndex(6, Site.TemplateId) ||
                !Save.SetBindingValueByIndex(7, Site.Until) || !Save.SetBindingValueByIndex(10, int32(Site.bSealed))) return false;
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

bool FGHCharacterStore::LoadHomes(uint32 Seed, GH::Home::FRegistry& Out)
{
    if (Players.IsEmpty() || !Open(Seed) ||
        !Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Homes(id TEXT PRIMARY KEY,revision INTEGER NOT NULL,")
            TEXT("owner TEXT NOT NULL,guest TEXT NOT NULL,access INTEGER NOT NULL,template TEXT NOT NULL,")
            TEXT("until INTEGER NOT NULL,world BLOB,crc INTEGER,sealed INTEGER NOT NULL,")
            TEXT("CHECK(owner<>'' OR (guest='' AND access=0 AND template='' AND until=0)),CHECK(")
            TEXT("sealed=0 OR (sealed=1 AND owner<>'' AND until>0 AND guest='' AND access=0)))"))) return false;
    GH::Home::FRegistry Registry;
    Registry.Names = Players;
    for (const auto& Definition : GetDefault<UGHPlanetCatalog>()->Planets)
    {
        if (Definition.Role != EGHPlanetRole::Home) continue;
        auto& Site = Registry.Sites.AddDefaulted_GetRef();
        Site.Id = Definition.Id;
        if (!ReadSite(Database, Site)) return false;
    }
    Out = MoveTemp(Registry);
    return true;
}

// 自然到期无需在线角色，单条带版本条件的语句原子封存，保留原世界。
bool FGHCharacterStore::SealHome(const GH::Home::FDeed& Site)
{
    return Galaxy && Site.bSealed && StoreChange(Database, GH::Home::FCommit{Site}) && ChangedOne();
}

bool FGHCharacterStore::ReadWorld(uint32 Seed, const GH::Home::FDeed& Site, TArray<uint8>& Out)
{
    FSQLitePreparedStatement Query;
    int32 CRC = 0;
    if (!Galaxy || *Galaxy != Seed || Site.Owner.IsEmpty() ||
        !Query.Create(Database, TEXT("SELECT crc,world FROM Homes WHERE id=?1 AND revision=?2 AND owner=?3 AND sealed=0"), Prepare) ||
        !Query.SetBindingValueByIndex(1, Site.Id) || !Query.SetBindingValueByIndex(2, Site.Revision) ||
        !Query.SetBindingValueByIndex(3, Site.Owner) || Query.Step(nullptr) != Step::Row) return false;
    return Query.GetColumnValueByIndex(0, CRC) && Query.GetColumnValueByIndex(1, Out) &&
        !Out.IsEmpty() && uint32(CRC) == FCrc::MemCrc32(Out.GetData(), Out.Num());
}

bool FGHCharacterStore::CommitHome(uint32 Seed, int32 Slot, FGHCharacterRecord& Record, const GH::Home::FCommit& Change)
{
    return CommitChange(Seed, Slot, Record, [&]{ return StoreChange(Database, Change); });
}
