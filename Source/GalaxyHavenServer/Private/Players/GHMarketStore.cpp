#include "Players/GHCharacterStore.h"
#include "Economy/GHMarketTrade.h"
#include "Inventory/GHItemCatalog.h"
#include "Players/GHCharacterRecord.h"
#include "SQLitePreparedStatement.h"

namespace GH::Market
{
    using A = EGHCommerceAction;
    using Step = ESQLitePreparedStatementStepResult;

    // 玩家整单挂售即托管。成交记录买家和时间，领取货款或退货后关闭，保留流水。
    // 地区收购使用同一流水，成交即结清。按星球、小时和商品汇总，不需另存扣减计数。
    static bool CreateMarket(FSQLiteDatabase& DB)
    {
        return DB.Execute(TEXT("CREATE TABLE IF NOT EXISTS Market(id INTEGER PRIMARY KEY,seller TEXT NOT NULL,")
            TEXT("revision INTEGER NOT NULL,product INTEGER NOT NULL,quantity INTEGER NOT NULL CHECK(quantity>0),")
            TEXT("price INTEGER NOT NULL CHECK(price>0),created INTEGER NOT NULL,expires INTEGER NOT NULL,")
            TEXT("region TEXT,buyer TEXT,sold INTEGER,settled INTEGER,UNIQUE(seller,revision))")) &&
            DB.Execute(TEXT("CREATE INDEX IF NOT EXISTS OpenLots ON Market(seller,expires) WHERE settled IS NULL")) &&
            DB.Execute(TEXT("CREATE INDEX IF NOT EXISTS VisibleLots ON Market(expires) WHERE settled IS NULL AND buyer IS NULL")) &&
            DB.Execute(TEXT("CREATE INDEX IF NOT EXISTS RegionSales ON Market(region,expires,product) WHERE region IS NOT NULL"));
    }

    static bool BindSql(FSQLitePreparedStatement& Query, FSQLiteDatabase& DB, const TCHAR* Sql, const auto&... Values)
    {
        int32 Index = 0;
        return Query.Create(DB, Sql, ESQLitePreparedStatementFlags::None) &&
            (Query.SetBindingValueByIndex(++Index, Values) && ...);
    }

    static bool ReadRegion(FSQLiteDatabase& DB, const FGHRegionalDemand& Rule, int32 Index, int64 Now,
        FGHMarketEntry& Row)
    {
        const auto* Item = Pack::FindItem(Rule.Item);
        if (!Item || Item->Material >= Inventory::MaterialCount()) return false;
        const int64 End = (Now / Hour + 1) * Hour;
        FSQLitePreparedStatement Query;
        int32 Sold = 0;
        if (!BindSql(Query, DB, TEXT("SELECT COALESCE(SUM(quantity),0) FROM Market WHERE region=?1 AND expires=?2 AND product=?3"),
            Rule.PlanetId, End, int32(Item->Entry)) || Query.Step(nullptr) != Step::Row ||
            !Query.GetColumnValueByIndex(0, Sold) || Sold < 0 || Sold > Quota) return false;
        if (Sold < Quota) QuoteRegion(Row, Index, Item->Material, Rule.UnitPrice, Sold, End);
        return true;
    }

    static bool ReadLot(FSQLitePreparedStatement& Query, FGHMarketEntry& Row)
    {
        int32 Product = 0, Mine = 0, Sold = 0;
        if (!Query.GetColumnValueByIndex(0, Row.Id) || !Query.GetColumnValueByIndex(1, Product) ||
            !Query.GetColumnValueByIndex(2, Row.Quantity) || !Query.GetColumnValueByIndex(3, Row.UnitPrice) ||
            !Query.GetColumnValueByIndex(4, Row.ExpiresAt) || !Query.GetColumnValueByIndex(5, Mine) ||
            !Query.GetColumnValueByIndex(6, Sold) || Product < 0 || Product > Pack::LastVariantId) return false;
        Row.Material = Pack::MaterialIndex(Pack::EEntry(Product));
        Row.bMine = Mine != 0;
        Row.bSold = Sold != 0;
        return Row.Material < Inventory::MaterialCount();
    }

    static bool WriteTrade(FSQLiteDatabase& DB, const FString& Actor, const FString& Planet,
        const FGHCommerceRequest& R, const FGHMarketEntry& Offer, int32 Revision)
    {
        const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
        FSQLitePreparedStatement Query;
        const int32 Product = int32(Pack::MaterialEntries()[R.Material]);
        switch (R.Action)
        {
        case A::List:
            return BindSql(Query, DB,
                TEXT("INSERT INTO Market(seller,revision,product,quantity,price,created,expires) ")
                TEXT("SELECT ?1,?2,?3,?4,?5,?6,?7 WHERE ")
                TEXT("(SELECT COUNT(*) FROM Market WHERE seller=?1 AND settled IS NULL)<?8 AND ")
                TEXT("(SELECT COUNT(*) FROM Market WHERE settled IS NULL AND buyer IS NULL AND expires>?6)<?9"),
                Actor, Revision, Product, R.Quantity, R.UnitPrice, Now, Now + Commerce::ListingHours * Hour,
                Commerce::SellerLimit, MaxOpenLots) && Query.Execute();
        case A::SellRegional:
            return BindSql(Query, DB,
                TEXT("INSERT INTO Market(seller,revision,product,quantity,price,created,expires,region,sold,settled) ")
                TEXT("SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?6,?6 WHERE ?6<?7 AND ?4=1 AND ?9<?10 AND ")
                TEXT("(SELECT COALESCE(SUM(quantity),0) FROM Market WHERE region=?8 AND expires=?7 AND product=?3)=?9"),
                Actor, Revision, Product, R.Quantity, R.UnitPrice, Now, Offer.ExpiresAt, Planet,
                Quota - Offer.Quantity, Quota) && Query.Execute();
        case A::Buy:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET buyer=?2,sold=?3 WHERE id=?1 AND seller<>?2 AND expires>?3 ")
                TEXT("AND buyer IS NULL AND settled IS NULL"), R.Id, Actor, Now) && Query.Execute();
        case A::Cancel:
        case A::Claim:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET settled=?3 WHERE id=?1 AND seller=?2 AND settled IS NULL ")
                TEXT("AND (buyer IS NOT NULL)=?4 AND (buyer IS NOT NULL OR expires<=?3)=?5"),
                R.Id, Actor, Now, int32(Offer.bSold), int32(R.Action == A::Claim)) && Query.Execute();
        default: return false;
        }
    }
}

bool FGHCharacterStore::OpenMarket(uint32 Seed, int32 Slot)
{
    if (!Galaxy || *Galaxy != Seed || !Players.IsValidIndex(Slot)) return false;
    if (!bMarketReady) bMarketReady = GH::Market::CreateMarket(Database);
    return bMarketReady;
}

bool FGHCharacterStore::ReadMarket(uint32 Seed, int32 Slot, const FString& Planet, TArray<FGHMarketEntry>& Out)
{
    using namespace GH::Market;
    if (!OpenMarket(Seed, Slot)) return false;
    TArray<FGHMarketEntry> Rows;
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    const auto Demand = GH::Commerce::Demand();
    for (int32 I = 0; I < Demand.Num(); ++I)
    {
        if (Demand[I].PlanetId != Planet) continue;
        FGHMarketEntry Quote;
        if (!ReadRegion(Database, Demand[I], I, Now, Quote))
        {
            UE_LOG(LogTemp, Error, TEXT("区域报价读取失败，已跳过 %s/%s"), *Planet, *Demand[I].Item);
            continue;
        }
        if (Quote.Quantity) Rows.Add(Quote);
    }
    // 分别索引本人的待结单和全服在售单。IN 按主键去重，不扫描已结历史。
    FSQLitePreparedStatement Query;
    if (!BindSql(Query, Database,
        TEXT("SELECT id,product,quantity,price,expires,seller=?1,buyer IS NOT NULL FROM Market WHERE id IN (")
        TEXT("SELECT id FROM Market WHERE seller=?1 AND settled IS NULL UNION ALL ")
        TEXT("SELECT id FROM Market WHERE buyer IS NULL AND expires>?2 AND settled IS NULL) ORDER BY id"),
        Players[Slot], Now)) return false;
    for (;;)
    {
        const auto Result = Query.Step(nullptr);
        if (Result == Step::Done) break;
        if (Result != Step::Row || !ReadLot(Query, Rows.AddDefaulted_GetRef())) return false;
    }
    Out = MoveTemp(Rows);
    return true;
}

FString FGHCharacterStore::TradeMarket(uint32 Seed, int32 Slot, const FString& Planet, const FGHCommerceRequest& Request,
    FGHCharacterRecord& Record, const FGHJournal& Live)
{
    using namespace GH::Market;
    if (Record.Planet != Planet || !OpenMarket(Seed, Slot)) return TEXT("市场暂不可用。");

    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    FGHMarketEntry Offer;
    if (Request.Action == A::SellRegional)
    {
        const auto Demand = GH::Commerce::Demand();
        if (Demand.IsEmpty()) return TEXT("区域收购已停用。");
        if (Request.Id >= 0 || Request.Id < -int64(Demand.Num()) * Quota) return TEXT("区域报价无效。");
        const int32 Index = int32((-1 - Request.Id) / Quota);
        if (Demand[Index].PlanetId != Planet || !ReadRegion(Database, Demand[Index], Index, Now, Offer))
            return TEXT("区域报价不可用。");
    }
    else if (Request.Action != A::List)
    {
        FSQLitePreparedStatement Query;
        if (!BindSql(Query, Database,
            TEXT("SELECT id,product,quantity,price,expires,seller=?1,buyer IS NOT NULL FROM Market WHERE id=?2 AND settled IS NULL"),
            Players[Slot], Request.Id) || Query.Step(nullptr) != Step::Row || !ReadLot(Query, Offer))
            return TEXT("订单不可用，请刷新。");
    }
    if (auto Error = PlanTrade(Request, Offer, Now, Record, Live); !Error.IsEmpty()) return Error;
    if (!CommitChange(Seed, Slot, Record, [&]
    {
        return WriteTrade(Database, Players[Slot], Planet, Request, Offer, Record.Journal.Revision);
    })) return TEXT("订单已变化、挂单已满或保存失败，未结算。");
    return {};
}
