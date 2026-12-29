#include "Data/GHOfferCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHJourneyRows.h"
#include "Data/GHProgressionRows.h"
#include "Economy/GHTradePlans.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Rewards/GHLootTable.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHItemReferencesTest, "GalaxyHaven.Inventory.ItemReferences",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHItemReferencesTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Offers;
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        return TestTrue(TEXT("正式目录不包含测试材料"), MaterialIndex(TEXT("Fiber")) == ResourceCount);

    // 用原表的副本验证新物品能参与交易、工单、制作、建造和掉落，无需修改正式报价。
    FCatalogRows Rows;
    if (!TestTrue(TEXT("读取营地配置"), Rows.Read().IsEmpty())) return false;
    auto* Shop = Rows.Shops.FindByPredicate([](const auto& Row){ return Row.Id == 1005; });
    auto* Work = Rows.Recipes.FindByPredicate([](const auto& Row){ return Row.Id == 2008; });
    auto* Craft = Rows.Recipes.FindByPredicate([](const auto& Row){ return Row.Id == 2002; });
    if (!TestTrue(TEXT("存在可替换的商品、工单和制作配方"), Shop && Work && Craft)) return false;
    const FString Original = Craft->Product;
    Shop->Item = Work->Product = TEXT("Fiber");
    Craft->Product = TEXT("130");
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
    const auto* Buy = Catalog.Shops.Find(Shop->Id);
    const auto* Order = Catalog.Recipes.Find(Work->Id);
    const auto* Gear = Catalog.Recipes.Find(Craft->Id);
    const auto* Mill = Catalog.Facilities.Find(Cost.OwnerId);
    const auto Fiber = MaterialIndex(TEXT("Fiber"));
    const auto Quote = GH::Economy::Price(Buy, nullptr);
    if (!TestTrue(TEXT("交易和工单发布稳定编号，报价与用料解析为同一材料索引"),
        Fiber == 8 && Buy && Buy->ProductId == 131 && Quote && Quote->Item == Fiber &&
        Order && Order->ProductId == Buy->ProductId && Order->Material() == Fiber &&
        Gear && Gear->ProductId == 130 && Gear->Material() == ResourceCount &&
        Gear->Inputs.Last().Item == Fiber && Mill && Mill->ProductId == INDEX_NONE &&
        Mill->Inputs.Last().Item == Fiber)) return false;
    // 改变引用写法不应改变报价，替换实际产物才影响配方版本。
    FGHOffers Restored;
    Shop->Item = Work->Product = Input.Material = Cost.Material = TEXT("131");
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
        Restored.Recipes.Find(Craft->Id) && Restored.Recipes.Find(Craft->Id)->ProductId == 129);
    Craft->Product = TEXT("386");
    TestTrue(TEXT("越界编号不能截断为有效装备"), BuildCatalog(Rows, Restored).Contains(TEXT("Product")) &&
        Restored.Recipes.Find(Craft->Id) && Restored.Recipes.Find(Craft->Id)->ProductId == 129);

    GH::Rewards::FLootRows Drops;
    Drops.Tables.AddDefaulted_GetRef().Id = 7099;
    auto& Drop = Drops.Entries.AddDefaulted_GetRef();
    Drop.TableId = 7099;
    Drop.SortOrder = 1;
    Drop.Material = TEXT("Fiber");
    Drop.Amount = 1;
    Drop.Weight = TEXT("1");
    FGHLootCatalog Loot;
    if (!TestTrue(TEXT("新材料可作为掉落"), GH::Rewards::BuildCatalog(Drops, Loot).IsEmpty() &&
        Loot.Find(7099) && Loot.Find(7099)->Draw(0) && Loot.Find(7099)->Draw(0)->Material == Fiber)) return false;
    const int32 Version = Loot.Version;
    Drop.Material = TEXT("131");
    TestTrue(TEXT("数字编号和材料键对应同一个掉落版本"), GH::Rewards::BuildCatalog(Drops, Loot).IsEmpty() &&
        Loot.Version == Version);
    Drop.Material = TEXT("TrailPack");
    TestTrue(TEXT("材料掉落拒绝装备且保留旧表"), GH::Rewards::BuildCatalog(Drops, Loot).Contains(TEXT("Material")) &&
        Loot.Version == Version);
    return true;
}
#endif
