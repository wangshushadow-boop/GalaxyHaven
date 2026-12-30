#include "Economy/GHMarketTrade.h"
#include "Economy/GHTradePlans.h"
#include "Players/GHCharacterRecord.h"

namespace GH::Market
{
    void QuoteRegion(FGHMarketEntry& Row, int32 Index, int32 Material, int32 Price, int32 Sold, int64 End)
    {
        // 地区报价使用负数编号。即使单价未变，成交量变化也使原报价失效。
        Row.Id = -1 - int64(Index) * Quota - Sold;
        Row.ExpiresAt = End;
        Row.bRegional = true;
        Row.Material = Material;
        Row.Quantity = Quota - Sold;
        Row.UnitPrice = Price - Sold / 20;
    }

    FString PlanTrade(const FGHCommerceRequest& Request, const FGHMarketEntry& Offer, int64 Now,
        FGHCharacterRecord& Record, const FGHJournal& Live)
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
        bool bReturn = false;
        if (Action != A::List)
        {
            if (!Offer.Id || Offer.Id != Request.Id || Offer.Material != Request.Material ||
                Offer.ExpiresAt != Request.ExpiresAt || Offer.UnitPrice != Request.UnitPrice ||
                Offer.bRegional != (Action == A::SellRegional) || Request.Quantity != (Offer.bRegional ? 1 : Offer.Quantity))
                return TEXT("报价已变更或订单失效，请刷新。");

            const auto Total = Economy::TradeValue(Offer.UnitPrice, Request.Quantity);
            if (!Total) return TEXT("无法计算整单价格。");
            const bool bExpired = Offer.ExpiresAt <= Now;
            if (Action == A::SellRegional && !bExpired) Coins = *Total;
            else if (Action == A::Buy && !Offer.bMine && !Offer.bSold && !bExpired)
            {
                Goods = Request.Quantity;
                Coins = -*Total;
            }
            else if (Action == A::Claim && Offer.bMine && Offer.bSold)
            {
                Goods = 0;
                Coins = *Total;
            }
            else if (Offer.bMine && !Offer.bSold && Action == (bExpired ? A::Claim : A::Cancel))
            {
                Goods = Request.Quantity;
                bReturn = true;
            }
            else return TEXT("当前订单不可执行此操作。");
        }

        int64 Balance = Live.Wallet.Balance;
        if (Economy::ApplyBalance(Balance, Coins) != EGHResult::Success) return TEXT("余额不足或超过上限。");
        if (Goods)
        {
            // 退货只允许一个归属。整笔入包影响交付预留时，丢弃本次背包试算，原货随角色待领。
            TOptional<FGHInventorySnapshot> Refund;
            auto& Bag = bReturn ? Refund.Emplace(Record.Bag) : Record.Bag;
            Inventory::FAmounts Change{};
            Change[Request.Material] = Goods;
            auto Result = Bag.PlanMaterials(Change);
            if (Result == E::Success) Result = Live.PendingGrants().Check(Bag);
            if (Result == E::Success)
            {
                if (bReturn) Record.Bag = MoveTemp(Bag);
            }
            else if (bReturn && (Result == E::NoCapacity || Result == E::NoSlot || Result == E::DeliveryBlocked))
            {
                Record.Drops.Add(FGHRewardDrop{0, 0, 0, Request.Material, Request.Quantity, {}, Request.Id});
                Record.Journal.LootChanged = Record.Journal.Revision + 1;
            }
            else return TEXT("请检查物资数量、背包空间及待交付预留。");
        }
        Record.Journal.SettleBalance(Balance, Record.Journal.Wallet.PlayedMs);
        return {};
    }
}
