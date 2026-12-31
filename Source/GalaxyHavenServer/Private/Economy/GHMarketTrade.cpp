#include "Economy/GHMarketTrade.h"
#include "Economy/GHTradePlans.h"
#include "Galaxy/GHTransit.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"
#include "Quest/GHQuestCatalog.h"

namespace GH::Market
{
    void QuoteRegion(FGHMarketEntry& Row, int32 Index, int32 Material, int32 Price, int32 Sold, int64 End)
    {
        // 地区报价使用负数编号。即使单价未变，成交量变化也使原报价失效。
        Row.Id = -1 - int64(Index) * Quota - Sold;
        Row.ExpiresAt = End;
        Row.bRegional = true;
        Row.bAvailable = true;
        Row.Material = Material;
        Row.Quantity = Quota - Sold;
        Row.UnitPrice = Price - Sold / 20;
    }

    void QuoteDelivery(FGHMarketEntry& Row, const FString& Planet)
    {
        auto& Terms = Row.Delivery;
        if (Row.bMine && Row.bSold)
        {
            Terms.Pending = 0;
            Row.bAvailable = true; // 卖家在任意公共站收款。
            return;
        }
        if (Row.bMine || Row.Incoming())
        {
            // 退货回原站，在途货物保留原目的地。下架后仅在主星代领。
            if (Row.bMine) Terms.Destination = Terms.Origin;
            if (!Quests::FreightStop(Terms.Destination)) Terms.Destination = GetDefault<UGHPlanetCatalog>()->DefaultId;
            Row.bAvailable = Terms.Destination == Planet;
            return;
        }

        Terms.Destination = Planet;
        Row.bAvailable = Terms.Origin == Planet;
        if (Row.bAvailable) return;
        const auto Quote = Transit::Quote(EGHRoute::Freight, Terms.Origin, Planet, Row.Quantity);
        if (!Quote.Valid()) return;
        Terms.Fee = Quote.Coins;
        Terms.Seconds = Quote.Seconds;
        Row.bAvailable = true;
    }

    FString PlanTrade(const FGHCommerceRequest& Request, const FGHMarketEntry& Offer, int64 Now,
        FGHCharacterRecord& Record, const FGHJournal& Live, int32& Pending)
    {
        using A = EGHCommerceAction;
        using E = Inventory::EChange;
        const auto Action = Request.Action;
        if (!Live.CanAdvance() || Record.Journal.Revision != Live.Revision ||
            Request.Material < 0 || Request.Material >= Inventory::MaterialCount() || Request.Quantity <= 0 ||
            Request.Quantity > Commerce::MaxQuantity || Request.UnitPrice <= 0 || Request.UnitPrice > Commerce::MaxUnitPrice)
            return TEXT("商品或交易数量、单价无效。");

        int32 Goods = -Request.Quantity;
        int64 Coins = 0;
        Pending = 0;
        if (Action != A::List)
        {
            if (!Offer.Id || Offer.Id != Request.Id || Offer.Material != Request.Material ||
                Offer.ExpiresAt != Request.ExpiresAt || Offer.UnitPrice != Request.UnitPrice ||
                Offer.Delivery != Request.Delivery || Request.Quantity != (Offer.bRegional ? 1 : Offer.Quantity))
                return TEXT("报价已变更或订单失效，请刷新。");
            if (Action == A::Refresh || Action != Offer.ActionAt(Now))
                return TEXT("当前订单不可执行此操作，请核对站点和到站时间。");

            const auto Total = Economy::TradeValue(Offer.UnitPrice, Request.Quantity);
            if (!Total) return TEXT("无法计算整单价格。");
            if (Action == A::SellRegional) Coins = *Total;
            else if (Offer.bMine && Offer.bSold)
            {
                Goods = 0;
                Coins = *Total;
            }
            else if (Offer.Delivery.Destination != Record.Planet) return TEXT("请到指定公共站办理。");
            else if (Action == A::Buy || Action == A::Ship)
            {
                Goods = Action == A::Buy ? Request.Quantity : 0;
                Coins = -*Total - Offer.Delivery.Fee;
            }
            else
            {
                // 已托管的货物允许分次入包。余货仍在该订单的指定站点，绝不进入跨星共享的奖励队列。
                Pending = Action == A::Pickup ? Offer.Delivery.Pending : Request.Quantity;
                Goods = Record.Bag.ReceiveAmount(Request.Material, Pending);
            }
        }

        int64 Balance = Live.Wallet.Balance;
        if (Economy::ApplyBalance(Balance, Coins) != EGHResult::Success) return TEXT("余额不足或超过上限。");
        if (Goods)
        {
            Inventory::FAmounts Change{};
            Change[Request.Material] = Goods;
            TOptional<FGHInventorySnapshot> Candidate;
            auto& Bag = Pending ? Candidate.Emplace(Record.Bag) : Record.Bag;
            auto Result = Bag.PlanMaterials(Change);
            if (Result == E::Success) Result = Live.PendingGrants().Check(Bag);
            if (Result == E::Success && Pending)
            {
                Record.Bag = MoveTemp(Bag);
                Pending -= Goods;
            }
            else if (Result != E::Success && (!Pending ||
                (Result != E::NoCapacity && Result != E::NoSlot && Result != E::DeliveryBlocked)))
                return TEXT("请检查物资数量、背包空间及待交付预留。");
        }
        if (Action == A::Pickup && Pending == Offer.Delivery.Pending)
            return TEXT("请先腾出背包空间，余货仍保存在本站。");
        Record.Journal.SettleBalance(Balance, Record.Journal.Wallet.PlayedMs);
        return {};
    }
}
