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
    const auto Plan = [&](FGHCharacterRecord& Next, int64 Now)
    {
        return GH::Market::PlanTrade(Order, Lot, Now, Next, Base.Journal).IsEmpty();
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
        TestTrue(TEXT("缩容后撤单及到期取回均整单转入待领，不改背包"),
            Plan(Next, Action == A::Cancel ? 99 : 100) && Next.Drops.Num() == 1 &&
            Next.Drops[0].MarketId == Lot.Id && Next.Drops[0].Material == Grain && Next.Drops[0].Amount == 99 &&
            Next.Journal.LootChanged == Next.Journal.Revision && Next.Bag.Revision == Base.Bag.Revision &&
            !Next.Bag.Quantity(Grain) && Next.Journal.Wallet.Balance == 500);
    }
    Lot.bMine = false;
    Order.Action = A::Buy;
    auto Buyer = Base;
    TestTrue(TEXT("买家容量不足不允许改为待领或扣款"), !Plan(Buyer, 99) && Buyer.Drops.IsEmpty() &&
        !Buyer.Bag.Quantity(Grain) && Buyer.Journal.Wallet.Balance == 500);
    Buyer.Bag.MaterialLimit = Order.Quantity = 64;
    TestTrue(TEXT("买家不得拆单"), !Plan(Buyer, 99) && !Buyer.Bag.Quantity(Grain) && Buyer.Journal.Wallet.Balance == 500);
    Buyer.Bag.MaterialLimit = Order.Quantity = Lot.Quantity;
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
    TestTrue(TEXT("到站签收不重复扣费"), Plan(Buyer, 129) && Buyer.Bag.Quantity(Grain) == 4 &&
        Buyer.Journal.Wallet.Balance == 485 && Buyer.Drops.IsEmpty());
    Lot.bArrived = true;
    Lot.Delivery.Destination = TEXT("B1");
    Quote();
    Buyer = Base;
    TestTrue(TEXT("非目的站不可签收"), !Plan(Buyer, 130));
    Lot.Delivery.Destination = TEXT("Closed");
    Quote();
    Buyer.Bag.MaterialLimit = 2;
    TestTrue(TEXT("目的站关闭，已到站货物回拨后可在主星签收转待领"), Lot.Delivery.Destination == Base.Planet &&
        Plan(Buyer, 122) && !Buyer.Bag.Quantity(Grain) && Buyer.Drops.Num() == 1 &&
        Buyer.Drops[0].MarketId == Lot.Id && Buyer.Drops[0].Amount == 4 && Buyer.Journal.Wallet.Balance == 485);

    Lot.bMine = true;
    Quote();
    Order.Action = A::Claim;
    auto Seller = Base;
    return TestTrue(TEXT("卖家仅领取货款，不得领取运费"), Plan(Seller, 132) && Seller.Journal.Wallet.Balance == 497);
}
#endif
