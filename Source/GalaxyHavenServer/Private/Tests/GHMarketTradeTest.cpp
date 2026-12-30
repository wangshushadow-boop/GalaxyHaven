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
    return TestTrue(TEXT("完整成交按原报价整笔结算"), Plan(Buyer, 99) && Buyer.Bag.Quantity(Grain) == 99 &&
        Buyer.Journal.Wallet.Balance == 203 && Buyer.Drops.IsEmpty());
}
#endif
