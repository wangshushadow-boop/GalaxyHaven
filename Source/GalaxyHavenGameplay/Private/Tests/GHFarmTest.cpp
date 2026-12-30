#include "Production/GHFarm.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHOfferCatalog.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Production/GHOrderRules.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFarmTest, "GalaxyHaven.Server.Farm",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFarmTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Production;
    using A = EGHFarmAction;
    FGHOffers Offers;
    if (!TestTrue(TEXT("读取正式配方及商品"), GH::Offers::LoadCatalog(Offers).IsEmpty())) return false;
    const auto Seed = MaterialIndex(TEXT("Seed")), Grain = MaterialIndex(TEXT("Grain"));
    const auto Egg = MaterialIndex(TEXT("Egg")), Flour = MaterialIndex(TEXT("Flour"));
    if (!TestTrue(TEXT("农产物均为可入库的正式材料"),
        Seed < MaterialCount() && Grain < MaterialCount() && Egg < MaterialCount() && Flour < MaterialCount())) return false;

    FGHInventorySnapshot Bag;
    Bag.Revision = 1;
    Bag.Layout.Initialize({});
    Bag.Chest.Init(0, MaterialCount());
    Bag.Chest[Soil] = Bag.Chest[Plank] = 2;
    int64 Balance = 2;
    if (!TestTrue(TEXT("使用真实商品买入一份谷种"),
        GH::Economy::Exchange(Offers.Shops.Find(1013), Bag, Balance, nullptr) == EGHResult::Success &&
        Bag.Quantity(Seed) == 1 && !Balance)) return false;

    FGHFarmState Farm;
    const auto Act = [&](A Action, int64 Time){ return Farm.Apply(Action, Bag, Balance, Time).IsEmpty(); };
    FAmounts ToChest{};
    ToChest[Seed] = -1;
    if (!TestTrue(TEXT("谷种从背包转出"), Bag.PlanMaterials(ToChest) == EChange::Success)) return false;
    ++Bag.Chest[Seed];
    if (!TestTrue(TEXT("建造和播种各扣料一次，欠费不雇工"),
        Act(A::BuildField, 1) && Act(A::BuildPen, 1) && !Act(A::Hire, 1) && Act(A::Sow, 1) &&
        !Act(A::Sow, 1) && !Bag.Chest[Seed] && !Bag.Chest[Soil] && !Bag.Chest[Plank])) return false;
    const int64 Harvest = Farm.Field.Due;
    if (!TestTrue(TEXT("收成先入库，喂鸡只占用部分谷物"),
        Farm.Advance(Bag, Harvest) && Act(A::Harvest, Harvest) && !Act(A::Harvest, Harvest) &&
        Act(A::Feed, Harvest) && Bag.Chest[Grain] == 2 && Farm.Valid())) return false;
    auto Returned = Bag.Chest;
    TestTrue(TEXT("未完批次仅退投入"), Farm.Recover(Returned) && Returned[Grain] == 4 && !Returned[Egg]);
    const int64 Pickup = Farm.Pen.Due;
    if (!TestTrue(TEXT("产蛋后只收取一次"), Farm.Advance(Bag, Pickup) && Act(A::CollectEggs, Pickup) &&
        !Act(A::CollectEggs, Pickup) && Bag.Chest[Egg] == 2 && Farm.Valid())) return false;

    FAmounts Take{};
    Swap(Take[Grain], Bag.Chest[Grain]);
    Swap(Take[Egg], Bag.Chest[Egg]);
    FGHProductionOrder Order;
    if (!TestTrue(TEXT("取出原料后沿用公共工位的加工和交付"),
        Bag.PlanMaterials(Take) == EChange::Success &&
        StartOrder(Offers.Recipes.Find(2014), 0, Bag, Order, nullptr) == EGHResult::Success && !Bag.Quantity(Grain))) return false;
    Order.Stage = FinishOrder(Order.Stage, true);
    return TestTrue(TEXT("加工只交付一次，保留待售鸡蛋"),
        CollectOrder(Order, Bag) == EGHResult::Success && CollectOrder(Order, Bag) != EGHResult::Success &&
        Bag.Quantity(Flour) == 1 && Bag.Quantity(Egg) == 2);
}
#endif
