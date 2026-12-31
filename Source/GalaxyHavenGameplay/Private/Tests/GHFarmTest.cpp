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
    TArray<FGHFarmEvent> Events;
    const auto Act = [&](A Action, int64 Time){ return Farm.Apply(Action, Bag, Balance, Time, &Events).IsEmpty(); };
    FAmounts ToChest{};
    ToChest[Seed] = -1;
    if (!TestTrue(TEXT("谷种从背包转出"), Bag.PlanMaterials(ToChest) == EChange::Success)) return false;
    ++Bag.Chest[Seed];
    Farm.Checkpoint(1, Bag.MaterialLimit);
    if (!TestTrue(TEXT("建造和播种各扣料一次，欠费不雇工"),
        Act(A::BuildField, 1) && Act(A::BuildPen, 1) && !Act(A::Hire, 1) && Act(A::Sow, 1) &&
        !Act(A::Sow, 1) && !Bag.Chest[Seed] && !Bag.Chest[Soil] && !Bag.Chest[Plank])) return false;
    if (!TestTrue(TEXT("只记录成功的两次建设和首次播种，拒绝伪造退款"),
        !Act(A::ReturnSeed, 1) && !Act(A::ReturnFeed, 1) && Events.Num() == 3 &&
        Events[0].Action == A::BuildField && Events[0].Input == 2 && Events[1].Action == A::BuildPen &&
        Events.Last().Action == A::Sow && Events.Last().Batch == 1 && Events.Last().Input == 1)) return false;
    const int64 Harvest = Farm.Field.Due;
    const int32 Revision = Bag.Revision;
    if (!TestTrue(TEXT("恰在成熟时收成，只提交一次库存版本，喂鸡只占用部分谷物"),
        Act(A::Harvest, Harvest) && Bag.Revision == Revision + 1 && !Act(A::Harvest, Harvest) &&
        Act(A::Feed, Harvest) && Bag.Chest[Grain] == 2 && Farm.Valid() && Events.Num() == 5 &&
        Events[3].Action == A::Harvest && Events[3].At == Harvest && Events[3].Output == 4 &&
        Events[4].Action == A::Feed && Events[4].Input == 2)) return false;
    auto Returned = Bag.Chest;
    TArray<FGHFarmEvent> Refund;
    const int64 Pickup = Farm.Pen.Due;
    TestTrue(TEXT("回收流水必须有实际时间"), !Farm.Recover(Returned, Pickup, 0, &Refund) &&
        Returned == Bag.Chest && Refund.IsEmpty());
    TestTrue(TEXT("封存后回拨不改变截止时间，按实际领取时间退料"),
        Farm.Recover(Returned, Pickup, Pickup - 1, &Refund) && Returned[Grain] == 4 && !Returned[Egg] &&
        Refund.Num() == 1 && Refund[0].Action == A::ReturnFeed && Refund[0].At == Pickup - 1);
    Returned = Bag.Chest;
    Refund.Reset();
    TestTrue(TEXT("截止时未完批次仅退投入，按实际回收时刻记账"), Farm.Recover(Returned, Pickup, Pickup + 60, &Refund) &&
        Returned[Grain] == 4 && !Returned[Egg] && Refund.Num() == 1 && Refund[0].Action == A::ReturnFeed &&
        Refund[0].Batch == 1 && Refund[0].Output == 2 && Refund[0].At == Pickup + 60);
    Returned = Bag.Chest;
    Refund.Reset();
    TestTrue(TEXT("星位下架不补产，退款时间不沿用最后一次生产时间"),
        Farm.Recover(Returned, 0, Pickup + 90, &Refund) && Returned[Grain] == 4 && !Returned[Egg] &&
        Refund.Num() == 1 && Refund[0].Action == A::ReturnFeed && Refund[0].At == Pickup + 90);
    if (!TestTrue(TEXT("产蛋后只收取一次"), Farm.Advance(Bag, Pickup) && Act(A::CollectEggs, Pickup) &&
        !Act(A::CollectEggs, Pickup) && Bag.Chest[Egg] == 2 && Farm.Valid())) return false;

    auto Limited = Bag;
    Limited.MaterialLimit = 20;
    Limited.Chest[Grain] = 16;
    Limited.Chest[Seed] = 10;
    Limited.Chest[Soil] = 2;
    FGHFarmState Away;
    int64 Pay = FGHFarmTerms::Current().HirePrice;
    TArray<FGHFarmEvent> Ledger;
    if (!TestTrue(TEXT("雇佣后记录开工与原星位容量"),
        Away.Apply(A::BuildField, Limited, Pay, 10, &Ledger).IsEmpty() &&
        Away.Apply(A::Hire, Limited, Pay, 10, &Ledger).IsEmpty() && !Pay && Away.MaterialLimit == 20 &&
        Ledger.Num() == 3 && Ledger[1].Cost == FGHFarmTerms::Current().HirePrice &&
        Ledger[2].Action == A::Sow && Ledger[2].Input == 1)) return false;
    Limited.MaterialLimit = 2048;
    auto Preview = Limited.Chest;
    if (!TestTrue(TEXT("主星扩容不能改变原星位回收额度，清单不写流水"),
        Away.Recover(Preview, 400) && Ledger.Num() == 3 && Away.Recover(Limited.Chest, 400, 500, &Ledger) &&
        Preview == Limited.Chest && Preview[Grain] == 20 && Preview[Seed] == 9 && Ledger.Num() == 4 &&
        Ledger.Last().Action == A::Harvest && Ledger.Last().Output == 4 && Ledger.Last().At == Away.Field.Due)) return false;

    // 追平时开工，租期截止当秒不属于可生产区间。清单和实际回收都不依赖在线计时器。
    FGHFarmState Deferred;
    Deferred.Field.bBuilt = Deferred.bHired = true;
    Deferred.MaterialLimit = Limited.MaterialLimit;
    Deferred.ChangedAt = 100;
    Deferred.Checkpoint(99, Limited.MaterialLimit);
    const int64 Due = 100 + FGHFarmTerms::Current().FieldSeconds;
    auto Stock = Bag.Chest;
    Stock[Grain] = 0;
    Stock[Seed] = 1;
    auto Early = Stock;
    Ledger.Reset();
    if (!TestTrue(TEXT("回拨跨退租，按追平时间开工且恰好到期只退料"),
        Deferred.Recover(Early, Due, Due + 10, &Ledger) && Early == Stock && Ledger.Num() == 2 &&
        Ledger[0].At == 100 && Ledger[1].Action == A::ReturnSeed && Ledger[1].At == Due + 10)) return false;
    Ledger.Reset();
    Preview = Stock;
    if (!TestTrue(TEXT("追平后成熟可回收，清单不消费复工请求"),
        Deferred.Recover(Preview, Due + 1) && Deferred.Recover(Stock, Due + 1, Due + 10, &Ledger) &&
        Preview == Stock && Stock[Grain] == 4 && !Stock[Seed] && Ledger.Num() == 2 &&
        Ledger[0].At == 100 && Ledger[1].Action == A::Harvest && Ledger[1].At == Due)) return false;
    Deferred.bHired = false;
    TestFalse(TEXT("未雇工不得挂起自动复工"), Deferred.Valid());
    FGHFarmState Unbuilt;
    Unbuilt.Checkpoint(100, Bag.MaterialLimit);
    auto Materials = Bag;
    Materials.Chest[Soil] = 2;
    TestTrue(TEXT("不能在材料存入之前建造"), Unbuilt.Valid() &&
        !Unbuilt.Apply(A::BuildField, Materials, Balance, 99).IsEmpty() && Materials.Chest[Soil] == 2 &&
        Unbuilt.Apply(A::BuildField, Materials, Balance, 100).IsEmpty());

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
