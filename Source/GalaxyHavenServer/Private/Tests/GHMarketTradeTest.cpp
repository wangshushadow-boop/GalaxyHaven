#include "Economy/GHMarketTrade.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Players/GHCharacterRecord.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMarketTradeTest, "GalaxyHaven.Server.MarketTrade",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHMarketTradeTest::RunTest(const FString&)
{
    using A = EGHCommerceAction;
    const auto Grain = GH::Inventory::MaterialIndex(TEXT("Grain"));
    if (!TestTrue(TEXT("正式谷物可交易"), Grain < GH::Inventory::MaterialCount())) return false;
    FGHCharacterRecord Base;
    Base.Planet = TEXT("C");
    Base.Bag.Revision = 1;
    Base.Bag.Layout.Initialize({});
    Base.Journal.Wallet.Balance = 500;
    FGHMarketEntry Lot;
    FGHCommerceRequest Order;
    Lot.Id = Order.Id = 7;
    Lot.Material = Order.Material = Grain;
    Lot.Quantity = Order.Quantity = 99;
    Lot.UnitPrice = Order.UnitPrice = 3;
    Lot.ExpiresAt = Order.ExpiresAt = 100;
    Lot.bMine = true;
    Lot.Delivery.Origin = Base.Planet;
    const auto Quote = [&]
    {
        GH::Market::QuoteDelivery(Lot, Base.Planet);
        Order.Delivery = Lot.Delivery;
    };
    Quote();
    int32 Pending = 0;
    const auto Plan = [&](FGHCharacterRecord& Next, int64 Now)
    {
        return GH::Market::PlanTrade(Order, Lot, Now, Next, Base.Journal, Pending).IsEmpty();
    };
    Order.Action = A::Cancel;
    auto Returned = Base;
    TestTrue(TEXT("空间足够时撤单直接退回原货"), Plan(Returned, 99) && Returned.Bag.Quantity(Grain) == 99 &&
        Returned.Drops.IsEmpty() && Returned.Journal.Wallet.Balance == 500);

    Base.Bag.MaterialLimit = 64;
    for (auto Action : {A::Cancel, A::Claim})
    {
        Order.Action = Action;
        auto Next = Base;
        TestTrue(TEXT("撤单及过期退回仅领取可容纳部分，余货不进入全局待领"),
            Plan(Next, Action == A::Cancel ? 99 : 100) && Pending == 35 && Next.Drops.IsEmpty() &&
            Next.Bag.Quantity(Grain) == 64 && Next.Journal.Wallet.Balance == 500);
        Lot.Delivery.Pending = Pending;
        Order.Action = A::Pickup;
        Quote();
        Next = Base;
        Next.Planet = TEXT("B1");
        TestTrue(TEXT("换站后不可领取原站退货"), !Plan(Next, 123));
        Next.Planet = Base.Planet;
        Next.Bag.MaterialLimit = 20;
        TestTrue(TEXT("退货余量可在原站继续分次领取"), Plan(Next, 123) && Pending == 15 &&
            Next.Bag.Quantity(Grain) == 20 && Next.Drops.IsEmpty());
        Lot.Delivery.Pending = Pending;
        Next = Base;
        TestTrue(TEXT("旧余量不可重放"), !Plan(Next, 124));
        Quote();
        TestTrue(TEXT("原站领完余货"), Plan(Next, 124) && !Pending && Next.Bag.Quantity(Grain) == 15);
        Lot.Delivery.Pending = 0;
        Quote();
    }
    Lot.bMine = false;
    Order.Action = A::Buy;
    auto Buyer = Base;
    TestTrue(TEXT("买家容量不足不允许改为待领或扣款"), !Plan(Buyer, 99) && Buyer.Drops.IsEmpty() &&
        !Buyer.Bag.Quantity(Grain) && Buyer.Journal.Wallet.Balance == 500);
    Buyer.Bag.MaterialLimit = Order.Quantity = 64;
    TestTrue(TEXT("买家不得拆单"), !Plan(Buyer, 99) && !Buyer.Bag.Quantity(Grain) && Buyer.Journal.Wallet.Balance == 500);
    Buyer.Bag.MaterialLimit = Order.Quantity = Lot.Quantity;
    Base.Journal.Wallet.Balance = Buyer.Journal.Wallet.Balance = 296;
    TestTrue(TEXT("余额不足时不入包、不推进版本"), !Plan(Buyer, 99) && !Buyer.Bag.Quantity(Grain) &&
        Buyer.Journal.Revision == Base.Journal.Revision && Buyer.Journal.Wallet.Balance == 296);
    Base.Journal.Wallet.Balance = Buyer.Journal.Wallet.Balance = 500;
    TestTrue(TEXT("完整成交按原报价整笔结算"), Plan(Buyer, 99) && Buyer.Bag.Quantity(Grain) == 99 &&
        Buyer.Journal.Wallet.Balance == 203 && Buyer.Drops.IsEmpty());

    Lot.Delivery.Origin = TEXT("A1");
    Order.Action = A::Ship;
    Quote();
    Buyer = Base;
    TestTrue(TEXT("超出货舱容量不得托运"), !Lot.bAvailable && !Plan(Buyer, 99));
    Lot.Quantity = Order.Quantity = 4;
    Quote();
    Order.Action = A::Buy;
    TestTrue(TEXT("异站购买不能绕开运费"), !Plan(Buyer, 99));
    Order.Action = A::Ship;
    --Order.Delivery.Fee;
    TestTrue(TEXT("拒绝篡改运费"), !Plan(Buyer, 99));
    Quote();
    TestTrue(TEXT("托运仅扣货款和运费，货物不入包"), Order.Delivery.Fee == 3 && Order.Delivery.Seconds == 30 &&
        Plan(Buyer, 99) && Buyer.Journal.Wallet.Balance == 485 && !Buyer.Bag.Quantity(Grain) && Buyer.Drops.IsEmpty());

    Base = Buyer;
    Lot.bSold = true;
    Lot.ArrivesAt = 129;
    Order.Action = A::Receive;
    Quote();
    TestTrue(TEXT("挂单过期不影响在途货物，拒绝提前签收"), !Plan(Buyer, 128) && !Buyer.Bag.Quantity(Grain));
    TestTrue(TEXT("本地倒计时结束不代表已到站"), Lot.ActionAt(129) == A::Refresh && !Plan(Buyer, 130));
    Lot.bArrived = true;
    TestTrue(TEXT("到站签收不重复扣费"), Plan(Buyer, 129) && Buyer.Bag.Quantity(Grain) == 4 &&
        Buyer.Journal.Wallet.Balance == 485 && Buyer.Drops.IsEmpty());
    Lot.Delivery.Destination = TEXT("B1");
    Quote();
    Buyer = Base;
    TestTrue(TEXT("非目的站不可签收"), !Plan(Buyer, 130));
    Lot.Delivery.Destination = TEXT("Closed");
    Quote();
    Buyer.Bag.MaterialLimit = 2;
    TestTrue(TEXT("目的站关闭，已确认到站的货物回拨后仍可在主星签收"),
        Lot.Delivery.Destination == Base.Planet && Plan(Buyer, 122) && Buyer.Bag.Quantity(Grain) == 2 &&
        Pending == 2 && Buyer.Drops.IsEmpty() && Buyer.Journal.Wallet.Balance == 485);
    Lot.Delivery.Pending = Pending;
    Quote();
    Order.Action = A::Pickup;
    Base = Buyer;
    TestTrue(TEXT("满包时保留余量"), !Plan(Buyer, 123) && Pending == 2 && Buyer.Drops.IsEmpty());
    Buyer.Bag.MaterialLimit = 4;
    Buyer.Planet = TEXT("A1");
    TestTrue(TEXT("已签收余货不可跨站领取"), !Plan(Buyer, 123));
    Buyer.Planet = Base.Planet;
    TestTrue(TEXT("主星代领后货款和运费均不重扣"), Plan(Buyer, 123) && !Pending &&
        Buyer.Bag.Quantity(Grain) == 4 && Buyer.Journal.Wallet.Balance == 485 && Buyer.Drops.IsEmpty());

    Lot.bMine = true;
    Quote();
    Order.Action = A::Claim;
    auto Seller = Base;
    return TestTrue(TEXT("卖家仅领取货款，不得领取运费"), !Lot.Delivery.Pending && Plan(Seller, 132) &&
        Seller.Journal.Wallet.Balance == 497);
}
#endif
