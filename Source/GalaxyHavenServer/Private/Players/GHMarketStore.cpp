#include "Players/GHCharacterStore.h"
#include "Economy/GHMarketTrade.h"
#include "Inventory/GHItemCatalog.h"
#include "Players/GHCharacterRecord.h"
#include "Planet/GHPlanetCatalog.h"
#include "SQLitePreparedStatement.h"

// 每单只有一份货。卖家收款 settled 与买家托运签收 received 独立，任一方均可先领取。
// pending 只记退货或签收后尚未入包的余量，仍占原挂单或托运额度。
// 地区收购使用同一流水，成交即结清。按星球、小时和商品汇总，不需另存扣减计数。
bool FGHCharacterStore::CreateMarket(bool bInterrupted)
{
    return Database.Execute(TEXT("CREATE TABLE IF NOT EXISTS Market(id INTEGER PRIMARY KEY,seller TEXT NOT NULL,")
        TEXT("revision INTEGER NOT NULL,product INTEGER NOT NULL,quantity INTEGER NOT NULL CHECK(quantity>0),")
        TEXT("price INTEGER NOT NULL CHECK(price>0),created INTEGER NOT NULL,expires INTEGER NOT NULL,")
        TEXT("region TEXT,buyer TEXT,sold INTEGER,settled INTEGER,origin TEXT NOT NULL DEFAULT '',")
        TEXT("destination TEXT NOT NULL DEFAULT '',fee INTEGER NOT NULL DEFAULT 0,due INTEGER NOT NULL DEFAULT 0,")
        TEXT("expired INTEGER NOT NULL DEFAULT 0 CHECK(expired=0 OR (expired=1 AND region IS NULL AND buyer IS NULL)),")
        TEXT("arrived INTEGER NOT NULL DEFAULT 0,received INTEGER,pending INTEGER NOT NULL DEFAULT 0,")
        TEXT("UNIQUE(seller,revision),CHECK(pending BETWEEN 0 AND quantity),")
        TEXT("CHECK(pending=0 OR (buyer IS NULL AND region IS NULL AND settled IS NOT NULL) OR received IS NOT NULL),")
        TEXT("CHECK((origin='')=(region IS NOT NULL)),")
        TEXT("CHECK((due=0 AND destination='' AND fee=0 AND arrived=0 AND received IS NULL) OR ")
        TEXT("(buyer IS NOT NULL AND sold IS NOT NULL AND due>sold AND fee>0 AND destination<>'' AND destination<>origin ")
        TEXT("AND arrived IN (0,1) AND (received IS NULL OR arrived=1))))")) &&
        Database.Execute(TEXT("CREATE INDEX IF NOT EXISTS SellerOrders ON Market(seller) ")
            TEXT("WHERE settled IS NULL OR (buyer IS NULL AND pending>0)")) &&
        Database.Execute(TEXT("CREATE INDEX IF NOT EXISTS VisibleLots ON Market(expires) WHERE expired=0 AND settled IS NULL AND buyer IS NULL")) &&
        Database.Execute(TEXT("CREATE INDEX IF NOT EXISTS BuyerOrders ON Market(buyer,due) ")
            TEXT("WHERE due>0 AND (received IS NULL OR pending>0)")) &&
        Database.Execute(TEXT("CREATE INDEX IF NOT EXISTS RegionSales ON Market(region,expires,product) WHERE region IS NOT NULL")) &&
        Database.Execute(TEXT("SELECT expired FROM Market LIMIT 0")) &&
        // 不能核实剩余时长时，未成交的货物留给原卖家领取，不改变已售运单。
        (!bInterrupted || Database.Execute(TEXT("UPDATE Market SET expired=1 WHERE expired=0 AND buyer IS NULL AND settled IS NULL")));
}

namespace GH::Market
{
    using A = EGHCommerceAction;
    using Step = ESQLitePreparedStatementStepResult;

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

    // 列顺序与 ReadLot 一一对应。列表与单笔成交仅筛选条件不同。
    static bool BindLots(FSQLitePreparedStatement& Query, FSQLiteDatabase& DB, const TCHAR* Filter,
        const FString& Player, int64 Key)
    {
        FString Sql = TEXT("SELECT id,product,quantity,price,expires,seller=?1,buyer IS NOT NULL,")
            TEXT("origin,destination,fee,due,arrived,pending,expired FROM Market WHERE ");
        Sql += Filter;
        return BindSql(Query, DB, *Sql, Player, Key);
    }

    static bool ReadLot(FSQLitePreparedStatement& Query, const FString& Planet, FGHMarketEntry& Row)
    {
        int32 Product = 0, Mine = 0, Sold = 0, Arrived = 0, Expired = 0;
        if (!Query.GetColumnValueByIndex(0, Row.Id) || !Query.GetColumnValueByIndex(1, Product) ||
            !Query.GetColumnValueByIndex(2, Row.Quantity) || !Query.GetColumnValueByIndex(3, Row.UnitPrice) ||
            !Query.GetColumnValueByIndex(4, Row.ExpiresAt) || !Query.GetColumnValueByIndex(5, Mine) ||
            !Query.GetColumnValueByIndex(6, Sold) || !Query.GetColumnValueByIndex(7, Row.Delivery.Origin) ||
            !Query.GetColumnValueByIndex(8, Row.Delivery.Destination) || !Query.GetColumnValueByIndex(9, Row.Delivery.Fee) ||
            !Query.GetColumnValueByIndex(10, Row.ArrivesAt) || !Query.GetColumnValueByIndex(11, Arrived) ||
            !Query.GetColumnValueByIndex(12, Row.Delivery.Pending) || !Query.GetColumnValueByIndex(13, Expired) ||
            Product < 0 || Product > Pack::LastVariantId) return false;
        Row.Material = Pack::MaterialIndex(Pack::EEntry(Product));
        Row.bMine = Mine != 0;
        Row.bSold = Sold != 0;
        Row.bExpired = Expired != 0;
        Row.bArrived = Arrived != 0;
        QuoteDelivery(Row, Planet);
        return Row.Material < Inventory::MaterialCount();
    }

    static bool WriteTrade(FSQLiteDatabase& DB, const FString& Actor, const FString& Planet,
        const FGHCommerceRequest& R, const FGHMarketEntry& Offer, int32 Revision, int32 Pending, int64 Now)
    {
        FSQLitePreparedStatement Query;
        if (Now <= 0) return false;
        const int32 Product = int32(Pack::MaterialEntries()[R.Material]);
        switch (R.Action)
        {
        case A::List:
            return BindSql(Query, DB,
                TEXT("INSERT INTO Market(seller,revision,product,quantity,price,created,expires,origin) ")
                TEXT("SELECT ?1,?2,?3,?4,?5,?6,?7,?10 WHERE ")
                TEXT("(SELECT COUNT(*) FROM Market WHERE seller=?1 AND (settled IS NULL OR (buyer IS NULL AND pending>0)))<?8 AND ")
                TEXT("(SELECT COUNT(*) FROM Market WHERE settled IS NULL AND buyer IS NULL AND expired=0 AND expires>?6)<?9"),
                Actor, Revision, Product, R.Quantity, R.UnitPrice, Now, Now + Commerce::ListingHours * Hour,
                Commerce::SellerLimit, MaxOpenLots, Planet) && Query.Execute();
        case A::SellRegional:
            return BindSql(Query, DB,
                TEXT("INSERT INTO Market(seller,revision,product,quantity,price,created,expires,region,sold,settled) ")
                TEXT("SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?6,?6 WHERE ?6<?7 AND ?4=1 AND ?9<?10 AND ")
                TEXT("(SELECT COALESCE(SUM(quantity),0) FROM Market WHERE region=?8 AND expires=?7 AND product=?3)=?9"),
                Actor, Revision, Product, R.Quantity, R.UnitPrice, Now, Offer.ExpiresAt, Planet,
                Quota - Offer.Quantity, Quota) && Query.Execute();
        case A::Buy:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET buyer=?2,sold=?3 WHERE id=?1 AND seller<>?2 AND expired=0 AND expires>?3 ")
                TEXT("AND buyer IS NULL AND settled IS NULL AND origin=?4"), R.Id, Actor, Now, Planet) && Query.Execute();
        case A::Ship:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET buyer=?2,sold=?3,destination=?4,fee=?5,due=?3+?6 ")
                TEXT("WHERE id=?1 AND seller<>?2 AND expired=0 AND expires>?3 AND buyer IS NULL AND settled IS NULL AND origin<>?4 ")
                TEXT("AND (SELECT COUNT(*) FROM Market WHERE buyer=?2 AND due>0 AND (received IS NULL OR pending>0))<?7"),
                R.Id, Actor, Now, Planet, Offer.Delivery.Fee, Offer.Delivery.Seconds, Commerce::ShipmentLimit) && Query.Execute();
        case A::Receive:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET received=?3,pending=?4 WHERE id=?1 AND buyer=?2 AND due>0 ")
                TEXT("AND received IS NULL AND arrived=1"), R.Id, Actor, Now, Pending) && Query.Execute();
        case A::Cancel:
        case A::Claim:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET settled=?3,pending=CASE WHEN buyer IS NULL THEN ?6 ELSE pending END ")
                TEXT("WHERE id=?1 AND seller=?2 AND settled IS NULL AND (buyer IS NOT NULL)=?4 ")
                TEXT("AND (buyer IS NOT NULL OR expired=1 OR expires<=?3)=?5"),
                R.Id, Actor, Now, int32(Offer.bSold), int32(R.Action == A::Claim), Pending) && Query.Execute();
        case A::Pickup:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET pending=?3 WHERE id=?1 AND COALESCE(buyer,seller)=?2 AND pending=?4 AND pending>?3"),
                R.Id, Actor, Pending, Offer.Delivery.Pending) && Query.Execute();
        default: return false;
        }
    }
}

bool FGHCharacterStore::OpenMarket(uint32 Seed, int32 Slot, int64 Now)
{
    if (!Galaxy || *Galaxy != Seed || !Players.IsValidIndex(Slot) || Now <= 0) return false;
    // 独立确认到期，不能随之后失败的订单或角色写入一起回滚。
    FSQLitePreparedStatement Expire;
    return GH::Market::BindSql(Expire, Database,
        TEXT("UPDATE Market SET expired=1 WHERE expired=0 AND buyer IS NULL AND settled IS NULL AND expires<=?1"),
        Now) && Expire.Execute();
}

bool FGHCharacterStore::ReadMarket(uint32 Seed, int32 Slot, const FString& Planet, TArray<FGHMarketEntry>& Out)
{
    using namespace GH::Market;
    const int64 Now = ServerSeconds();
    if (!GetDefault<UGHPlanetCatalog>()->IsFreightStop(Planet) || !OpenMarket(Seed, Slot, Now)) return false;
    TArray<FGHMarketEntry> Rows;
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
    // 按服务器时钟惰性补算。已经确认到站的货物在回拨后也可签收。
    FSQLitePreparedStatement Arrivals;
    if (!BindSql(Arrivals, Database,
        TEXT("UPDATE Market SET arrived=1 WHERE buyer=?1 AND due>0 AND (received IS NULL OR pending>0) AND arrived=0 AND due<=?2"),
        Players[Slot], Now) || !Arrivals.Execute()) return false;
    // 分别索引本人的待结单、待签收和全服在售单。IN 按主键去重，不扫描已结历史。
    FSQLitePreparedStatement Query;
    if (!BindLots(Query, Database,
        TEXT("id IN (")
        TEXT("SELECT id FROM Market WHERE seller=?1 AND (settled IS NULL OR (buyer IS NULL AND pending>0)) UNION ALL ")
        TEXT("SELECT id FROM Market WHERE buyer=?1 AND due>0 AND (received IS NULL OR pending>0) UNION ALL ")
        TEXT("SELECT id FROM Market WHERE buyer IS NULL AND expired=0 AND expires>?2 AND settled IS NULL) ORDER BY id"),
        Players[Slot], Now)) return false;
    for (;;)
    {
        const auto Result = Query.Step(nullptr);
        if (Result == Step::Done) break;
        if (Result != Step::Row || !ReadLot(Query, Planet, Rows.AddDefaulted_GetRef())) return false;
    }
    Out = MoveTemp(Rows);
    return true;
}

FString FGHCharacterStore::TradeMarket(uint32 Seed, int32 Slot, const FString& Planet, const FGHCommerceRequest& Request,
    FGHCharacterRecord& Record, const FGHJournal& Live)
{
    using namespace GH::Market;
    const int64 Now = ServerSeconds();
    if (Record.Planet != Planet || !GetDefault<UGHPlanetCatalog>()->IsFreightStop(Planet) || !OpenMarket(Seed, Slot, Now))
        return TEXT("市场暂不可用。");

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
        if (!BindLots(Query, Database,
            TEXT("id=?2 AND ((settled IS NULL AND (buyer IS NULL OR seller=?1)) OR ")
            TEXT("(buyer=?1 AND due>0 AND received IS NULL) OR (pending>0 AND COALESCE(buyer,seller)=?1))"),
            Players[Slot], Request.Id) || Query.Step(nullptr) != Step::Row || !ReadLot(Query, Planet, Offer))
            return TEXT("订单不可用，请刷新。");
    }
    int32 Pending = 0;
    if (auto Error = PlanTrade(Request, Offer, Now, Record, Live, Pending); !Error.IsEmpty()) return Error;
    if (!CommitChange(Seed, Slot, &Record, [&]
    {
        return WriteTrade(Database, Players[Slot], Planet, Request, Offer, Record.Journal.Revision, Pending, ServerSeconds());
    })) return TEXT("订单已变化、挂单或托运已满，或保存失败，未结算。");
    return {};
}
