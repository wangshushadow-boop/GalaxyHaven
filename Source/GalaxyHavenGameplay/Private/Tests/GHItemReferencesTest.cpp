#include "Data/GHOfferCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHJourneyRows.h"
#include "Data/GHProgressionRows.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Production/GHProductionPlans.h"
#include "Rewards/GHLootTable.h"
#include "Rewards/GHRewardQueue.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHItemReferencesTest, "GalaxyHaven.Inventory.ItemReferences",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHItemReferencesTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Offers;
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        return TestTrue(TEXT("正式目录不包含测试材料"), MaterialIndex(TEXT("Fiber")) == ResourceCount);

    const auto* Material = GH::Pack::FindItem(TEXT("Fiber"));
    const auto* Pack = GH::Pack::FindItem(TEXT("TrailPack"));
    const auto* Helmet = GH::Pack::FindItem(TEXT("PracticeHelmet"));
    const auto Fiber = MaterialIndex(TEXT("Fiber"));
    if (!TestTrue(TEXT("新材料和装备由配置解析"), Material && Pack && Helmet && Fiber < MaterialCount() &&
        GH::Pack::MaterialEntries()[Fiber] == Material->Entry)) return false;
    const FString Numeric = FString::FromInt(int32(Material->Entry));
    // 用原表的副本验证新物品能参与交易、工单、制作、建造和掉落，无需修改正式报价。
    FCatalogRows Rows;
    if (!TestTrue(TEXT("读取营地配置"), Rows.Read().IsEmpty())) return false;
    auto* Shop = Rows.Shops.FindByPredicate([](const auto& Row){ return Row.Id == 1005; });
    auto* Work = Rows.Recipes.FindByPredicate([](const auto& Row){ return Row.Id == 2008; });
    auto* Craft = Rows.Recipes.FindByPredicate([](const auto& Row){ return Row.Id == 2002; });
    if (!TestTrue(TEXT("存在可替换的商品、工单和制作配方"), Shop && Work && Craft)) return false;
    const FString Original = Craft->Product;
    Shop->Item = Work->Product = TEXT("Fiber");
    Craft->Product = FString::FromInt(int32(Pack->Entry));
    auto& Input = Rows.RecipeInputs.AddDefaulted_GetRef();
    Input.OwnerId = Craft->Id;
    Input.Material = TEXT("Fiber");
    Input.Quantity = TEXT("1");
    auto& Cost = Rows.FacilityCosts.Add_GetRef(Input);
    Cost.OwnerId = 8001;

    FGHOffers Catalog;
    if (const FString Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    auto Mistyped = Rows;
    auto* WrongItem = Mistyped.Shops.FindByPredicate([Shop](const auto& Row){ return Row.Id == Shop->Id; });
    WrongItem->UnitPrice = TEXT("Economy.BuyMetalPrice");
    FGHOffers Rejected;
    TestTrue(TEXT("新材料不可借用金属价格键"), BuildCatalog(Mistyped, Rejected).Contains(TEXT("UnitPrice")) &&
        !Rejected.Shops.Version);
    const auto* Buy = Catalog.Shops.Find(Shop->Id);
    const auto* Order = Catalog.Recipes.Find(Work->Id);
    const auto* Gear = Catalog.Recipes.Find(Craft->Id);
    const auto* Mill = Catalog.Facilities.Find(Cost.OwnerId);
    const auto Quote = GH::Economy::Price(Buy, nullptr);
    const auto UsesFiber = [Fiber](const auto& Ingredient){ return Ingredient.Item == Fiber; };
    if (!TestTrue(TEXT("交易和工单发布稳定编号，报价与用料解析为同一材料索引"),
        Buy && Buy->ProductId == int32(Material->Entry) && Quote && Quote->Item == Fiber && Quote->Quantity > 0 &&
        Order && Order->ProductId == Buy->ProductId && Order->Material() == Fiber &&
        Gear && Gear->EquipmentProduct() == Pack && Gear->Material() == ResourceCount &&
        Gear->Inputs.ContainsByPredicate(UsesFiber) && Mill && Mill->ProductId == INDEX_NONE &&
        Mill->Inputs.ContainsByPredicate(UsesFiber))) return false;

    // 用实际报价、原料数量和产量走完交易、开工、完工、领取，共用同一个背包。
    FGHInventorySnapshot Bag;
    Bag.Revision = 1;
    FAmounts Initial{};
    for (const auto& Part : Order->Inputs) Initial[Part.Item] = Part.Quantity.Get(nullptr);
    Bag.Layout.Initialize(Initial);
    int64 Balance = -Quote->Coins;
    if (!TestTrue(TEXT("交易按报价入包并扣款"), GH::Economy::Exchange(Buy, Bag, Balance, nullptr) == EGHResult::Success &&
        !Balance && Bag.Quantity(Fiber) == Quote->Quantity && Bag.Layout.Has(Material->Entry))) return false;
    FGHProductionOrder Job;
    const int32 Yield = Order->Quantity.Get(nullptr);
    if (!TestTrue(TEXT("开工扣料并锁定新材料产量"), GH::Production::StartOrder(Order, Order->FacilityId, Bag, Job, nullptr)
        == EGHResult::Success && Job.Stage == EGHOrder::Running && Job.Produced(Fiber) == Yield &&
        Bag.Quantity(Fiber) == Quote->Quantity)) return false;
    for (const auto& Part : Order->Inputs)
        TestTrue(TEXT("开工消耗全部已备原料"), Job.Consumed(Part.Item) == Initial[Part.Item] && !Bag.Quantity(Part.Item));
    Job.Stage = GH::Production::FinishOrder(Job.Stage, true);
    if (!TestTrue(TEXT("完工领取一次，重复领取不增产"), GH::Production::CollectOrder(Job, Bag) == EGHResult::Success &&
        GH::Production::CollectOrder(Job, Bag) == EGHResult::NotReady && Bag.Quantity(Fiber) == Quote->Quantity + Yield))
        return false;
    // 改变引用写法不应改变报价，替换实际产物才影响配方版本。
    FGHOffers Restored;
    Shop->Item = Work->Product = Input.Material = Cost.Material = Numeric;
    Craft->Product = TEXT("TrailPack");
    TestTrue(TEXT("编号和物品键解析成同一份目录"), BuildCatalog(Rows, Restored).IsEmpty() &&
        Catalog.Recipes.Version == Restored.Recipes.Version && Catalog.Shops.Version == Restored.Shops.Version &&
        Catalog.Facilities.Version == Restored.Facilities.Version);
    Craft->Product = Original;
    TestTrue(TEXT("只替换同槽装备也会更新配方版本"), BuildCatalog(Rows, Restored).IsEmpty() &&
        Catalog.Recipes.Version != Restored.Recipes.Version && Catalog.Shops.Version == Restored.Shops.Version &&
        Catalog.Facilities.Version == Restored.Facilities.Version);
    Craft->Product = TEXT("PracticeHelmet");
    TestTrue(TEXT("支持制作没有扩展格的头部装备"), BuildCatalog(Rows, Restored).IsEmpty() &&
        Restored.Recipes.Find(Craft->Id) && Restored.Recipes.Find(Craft->Id)->EquipmentProduct() == Helmet);
    Craft->Product = FString::FromInt(int32(Pack->Entry) + MAX_uint8 + 1);
    TestTrue(TEXT("越界编号不能截断为有效装备"), BuildCatalog(Rows, Restored).Contains(TEXT("Product")) &&
        Restored.Recipes.Find(Craft->Id) && Restored.Recipes.Find(Craft->Id)->EquipmentProduct() == Helmet);

    GH::Rewards::FLootRows Drops;
    if (!TestTrue(TEXT("读取正式掉落配置"), Drops.Read(GH::Data::EWorldFixture::None).IsEmpty() &&
        !Drops.Entries.IsEmpty())) return false;
    const int32 TableId = Drops.Entries[0].TableId;
    const auto SetMaterial = [&](const FString& Key)
    {
        for (auto& Entry : Drops.Entries)
            if (Entry.TableId == TableId) Entry.Material = Key;
    };
    SetMaterial(TEXT("Fiber"));
    FGHLootCatalog Loot;
    if (!TestTrue(TEXT("新材料可作为掉落"), GH::Rewards::BuildCatalog(Drops, Loot).IsEmpty())) return false;
    const auto* Table = Loot.Find(TableId);
    const auto* Draw = Table ? Table->Draw(0) : nullptr;
    if (!TestTrue(TEXT("抽样命中新材料"), Draw && Draw->Material == Fiber)) return false;
    FGHLootSummary Summary;
    Summary.Pending = 1;
    Summary.Material = Draw->Material;
    Summary.Amount = Draw->Amount;
    Summary.TableId = TableId;
    Summary.Version = Table->Version;
    TestTrue(TEXT("掉落与交易和工单在同一材料下标累加"), GH::Rewards::PlanLoot(Summary, Bag) == EGHResult::Success &&
        Bag.Quantity(Fiber) == Quote->Quantity + Yield + Draw->Amount);
    const int32 Version = Loot.Version;
    SetMaterial(Numeric);
    TestTrue(TEXT("数字编号和材料键对应同一个掉落版本"), GH::Rewards::BuildCatalog(Drops, Loot).IsEmpty() &&
        Loot.Version == Version);
    SetMaterial(TEXT("TrailPack"));
    TestTrue(TEXT("材料掉落拒绝装备且保留旧表"), GH::Rewards::BuildCatalog(Drops, Loot).Contains(TEXT("Material")) &&
        Loot.Version == Version);
    return true;
}
#endif
