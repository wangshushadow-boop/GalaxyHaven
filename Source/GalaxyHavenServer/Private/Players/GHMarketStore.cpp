#include "Players/GHCharacterStore.h"
#include "Economy/GHCommerce.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHItemCatalog.h"
#include "Players/GHCharacterRecord.h"
#include "SQLitePreparedStatement.h"

namespace GH::Market
{
    using A = EGHCommerceAction;
    using Step = ESQLitePreparedStatementStepResult;
    constexpr int32 Hour = 3600;
    constexpr int32 Quota = 60;
    constexpr int32 MaxOpenLots = 64;

    // 玩家整单挂售即托管。成交记录买家和时间，领取货款或退货后关闭，保留流水。
    // 地区收购使用同一流水，成交即结清。按星球、小时和商品汇总，不需另存扣减计数。
    static bool CreateMarket(FSQLiteDatabase& DB)
    {
        return DB.Execute(TEXT("CREATE TABLE IF NOT EXISTS Market(id INTEGER PRIMARY KEY,seller TEXT NOT NULL,")
            TEXT("revision INTEGER NOT NULL,product INTEGER NOT NULL,quantity INTEGER NOT NULL CHECK(quantity>0),")
            TEXT("price INTEGER NOT NULL CHECK(price>0),created INTEGER NOT NULL,expires INTEGER NOT NULL,")
            TEXT("region TEXT,buyer TEXT,sold INTEGER,settled INTEGER,UNIQUE(seller,revision))")) &&
            DB.Execute(TEXT("CREATE INDEX IF NOT EXISTS OpenLots ON Market(seller,expires) WHERE settled IS NULL")) &&
            DB.Execute(TEXT("CREATE INDEX IF NOT EXISTS RegionSales ON Market(region,expires,product) WHERE region IS NOT NULL"));
    }

    static bool BindSql(FSQLitePreparedStatement& Query, FSQLiteDatabase& DB, const TCHAR* Sql, const auto&... Values)
    {
        int32 Index = 0;
        return Query.Create(DB, Sql, ESQLitePreparedStatementFlags::None) &&
            (Query.SetBindingValueByIndex(++Index, Values) && ...);
    }

    static bool RegionalOffers(FSQLiteDatabase& DB, const FString& Planet, int64 Now, TArray<FGHMarketEntry>& Rows)
    {
        const auto Demand = Commerce::Demand();
        const int64 End = (Now / Hour + 1) * Hour;
        for (int32 I = 0; I < Demand.Num(); ++I)
        {
            const auto& Rule = Demand[I];
            if (Planet != Rule.PlanetId) continue;
            const auto* Item = Pack::FindItem(Rule.Item);
            if (!Item || Item->Material >= Inventory::MaterialCount()) continue;
            FSQLitePreparedStatement Query;
            int32 Sold = 0;
            if (!BindSql(Query, DB, TEXT("SELECT COALESCE(SUM(quantity),0) FROM Market WHERE region=?1 AND expires=?2 AND product=?3"),
                Planet, End, int32(Item->Entry)) || Query.Step(nullptr) != Step::Row ||
                !Query.GetColumnValueByIndex(0, Sold) || Sold < 0 || Sold > Quota) return false;
            if (Sold == Quota) continue;
            auto& Row = Rows.AddDefaulted_GetRef();
            // 地区报价使用负数编号。即使单价未变，成交量变化也使原报价失效。
            Row.Id = -1 - int64(I) * Quota - Sold;
            Row.ExpiresAt = End;
            Row.bRegional = true;
            Row.Material = Item->Material;
            Row.Quantity = Quota - Sold;
            Row.UnitPrice = Rule.UnitPrice - Sold / 20;
        }
        return true;
    }

    static bool WriteTrade(FSQLiteDatabase& DB, const FString& Actor, const FString& Planet,
        const FGHCommerceRequest& R, const FGHMarketEntry* Offer, int32 Revision)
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
                Actor, Revision, Product, R.Quantity, R.UnitPrice, Now, Offer->ExpiresAt, Planet,
                Quota - Offer->Quantity, Quota) && Query.Execute();
        case A::Buy:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET buyer=?2,sold=?3 WHERE id=?1 AND seller<>?2 AND expires>?3 ")
                TEXT("AND buyer IS NULL AND settled IS NULL"), R.Id, Actor, Now) && Query.Execute();
        case A::Cancel:
        case A::Claim:
            return BindSql(Query, DB,
                TEXT("UPDATE Market SET settled=?3 WHERE id=?1 AND seller=?2 AND settled IS NULL ")
                TEXT("AND (buyer IS NOT NULL)=?4 AND (buyer IS NOT NULL OR expires<=?3)=?5"),
                R.Id, Actor, Now, int32(Offer->bSold), int32(R.Action == A::Claim)) && Query.Execute();
        default: return false;
        }
    }
}

bool FGHCharacterStore::ReadMarket(uint32 Seed, int32 Slot, const FString& Planet, TArray<FGHMarketEntry>& Out)
{
    using namespace GH::Market;
    if (!Galaxy || *Galaxy != Seed || !Players.IsValidIndex(Slot)) return false;
    if (!bMarketReady && !CreateMarket(Database)) return false;
    bMarketReady = true;
    TArray<FGHMarketEntry> Rows;
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    if (!RegionalOffers(Database, Planet, Now, Rows)) return false;
    FSQLitePreparedStatement Query;
    if (!BindSql(Query, Database,
        TEXT("SELECT id,product,quantity,price,expires,seller=?1,buyer IS NOT NULL FROM Market ")
        TEXT("WHERE settled IS NULL AND (seller=?1 OR (buyer IS NULL AND expires>?2)) ORDER BY id"),
        Players[Slot], Now)) return false;
    for (;;)
    {
        const auto Result = Query.Step(nullptr);
        if (Result == Step::Done) break;
        auto& Row = Rows.AddDefaulted_GetRef();
        int32 Product = 0, Mine = 0, Sold = 0;
        if (Result != Step::Row || !Query.GetColumnValueByIndex(0, Row.Id) ||
            !Query.GetColumnValueByIndex(1, Product) || !Query.GetColumnValueByIndex(2, Row.Quantity) ||
            !Query.GetColumnValueByIndex(3, Row.UnitPrice) || !Query.GetColumnValueByIndex(4, Row.ExpiresAt) ||
            !Query.GetColumnValueByIndex(5, Mine) || !Query.GetColumnValueByIndex(6, Sold) ||
            Product < 0 || Product > GH::Pack::LastVariantId) return false;
        Row.Material = GH::Pack::MaterialIndex(GH::Pack::EEntry(Product));
        if (Row.Material >= GH::Inventory::MaterialCount()) return false;
        Row.bMine = Mine != 0;
        Row.bSold = Sold != 0;
    }
    Out = MoveTemp(Rows);
    return true;
}

FString FGHCharacterStore::TradeMarket(uint32 Seed, int32 Slot, const FString& Planet, const FGHCommerceRequest& Request,
    FGHCharacterRecord& Record, const FGHJournal& Live)
{
    using namespace GH;
    using A = EGHCommerceAction;
    const A Action = Request.Action;
    if (Record.Planet != Planet || !Live.CanAdvance() || Record.Journal.Revision != Live.Revision ||
        !Pack::MaterialEntries().IsValidIndex(Request.Material) || Request.Quantity <= 0 ||
        Request.Quantity > Commerce::MaxQuantity || Request.UnitPrice <= 0 || Request.UnitPrice > Commerce::MaxUnitPrice)
        return TEXT("商品或交易数量、单价无效。");

    TArray<FGHMarketEntry> Rows;
    if (!ReadMarket(Seed, Slot, Planet, Rows)) return TEXT("市场暂不可用。");
    const FGHMarketEntry* Offer = nullptr;
    int32 Goods = -Request.Quantity;
    int64 Coins = 0;
    if (Action != A::List)
    {
        Offer = Rows.FindByPredicate([&](const auto& Row){ return Row.Id == Request.Id; });
        if (!Offer || Offer->Material != Request.Material || Offer->ExpiresAt != Request.ExpiresAt ||
            Offer->UnitPrice != Request.UnitPrice || Offer->bRegional != (Action == A::SellRegional) ||
            Request.Quantity != (Offer->bRegional ? 1 : Offer->Quantity))
            return TEXT("报价已变更或订单失效，请刷新。");

        const auto Total = Economy::TradeValue(Offer->UnitPrice, Request.Quantity);
        if (!Total) return TEXT("无法计算整单价格。");
        const bool bExpired = Offer->ExpiresAt <= FDateTime::UtcNow().ToUnixTimestamp();
        if (Action == A::SellRegional && !bExpired) Coins = *Total;
        else if (Action == A::Buy && !Offer->bMine && !Offer->bSold && !bExpired)
        {
            Goods = Request.Quantity;
            Coins = -*Total;
        }
        else if (Action == A::Claim && Offer->bMine && Offer->bSold)
        {
            Goods = 0;
            Coins = *Total;
        }
        else if (Offer->bMine && !Offer->bSold && Action == (bExpired ? A::Claim : A::Cancel))
            Goods = Request.Quantity;
        else return TEXT("当前订单不可执行此操作。");
    }

    int64 Balance = Live.Wallet.Balance;
    if (Economy::ApplyBalance(Balance, Coins) != EGHResult::Success) return TEXT("余额不足或超过上限。");
    if (Goods)
    {
        Inventory::FAmounts Change{};
        Change[Request.Material] = Goods;
        if (Record.Bag.PlanMaterials(Change) != Inventory::EChange::Success ||
            Live.PendingGrants().Check(Record.Bag) != Inventory::EChange::Success)
            return TEXT("请检查物资数量、背包空间及待交付预留。");
    }
    Record.Journal.SettleBalance(Balance, Record.Journal.Wallet.PlayedMs);
    if (!CommitChange(Seed, Slot, Record, [&]
    {
        return Market::WriteTrade(Database, Players[Slot], Planet, Request, Offer, Record.Journal.Revision);
    })) return TEXT("订单已变化、挂单已满或保存失败，未结算。");
    return {};
}
