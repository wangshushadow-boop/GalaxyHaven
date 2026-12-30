#include "Data/GHOfferCatalog.h"
#include "Economy/GHTradePlans.h"
#include "Economy/GHWallet.h"
#include "Data/GHOfferRules.h"
#include "Production/GHOrderRules.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Data/GHDataTables.h"
#include "Data/GHJourneyRows.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHCatalogLimits.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJourneyCatalogTest, "GalaxyHaven.Journey.CatalogRules",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHJourneyCatalogTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Offers;
    using A = EGHAction;

    {
        FGHWallet Wallet;
        Wallet.RentGoal = 200;
        Wallet.Settle(0, false, 500);
        TestEqual(TEXT("无收支不计入首笔收入"), Wallet.FirstIncomeMs, int64(-1));
        Wallet.Settle(10, false, 9000);
        Wallet.Settle(0, true, 12000);
        Wallet.PlayedMs = 15000;
        auto Resumed = Wallet;
        Resumed.Settle(200, true, Resumed.PlayedMs + 3000);
        Resumed.Settle(20, true, 20000);
        Resumed.Settle(220, true, 21000);
        TestFalse(TEXT("拒绝晚于累计时长的存档里程碑"), Resumed.Valid());
        Resumed.PlayedMs = 21000;
        TestTrue(TEXT("重登、消费和再次达标均不覆盖首次用时"), Resumed.FirstIncomeMs == 9000 &&
            Resumed.FirstSkillMs == 12000 && Resumed.FirstRentMs == 18000 && Resumed.Balance == 220 && Resumed.Valid());
    }
    {
        using GH::Data::ParseInteger;
        int32 Value = -1;
        for (const TCHAR* Bad : {TEXT(""), TEXT("+1"), TEXT("-1"), TEXT(" 1"), TEXT("1 "), TEXT("1.0"), TEXT("2147483648")})
            TestTrue(*FString::Printf(TEXT("整数格式错误或溢出时保留原值 [%s]"), Bad),
                !ParseInteger(Bad, 0, MAX_int32, Value) && Value == -1);
        TestTrue(TEXT("超过字段上限不写入"), !ParseInteger(TEXT("11"), 1, 10, Value) && Value == -1);
        TestTrue(TEXT("低于字段下限仍写入解析值"), !ParseInteger(TEXT("09"), 10, 20, Value) && Value == 9);
        TestTrue(TEXT("允许零值和前导零"), ParseInteger(TEXT("000"), 0, 0, Value) && Value == 0);
        TestTrue(TEXT("允许最大整数"), ParseInteger(TEXT("02147483647"), 1, MAX_int32, Value) && Value == MAX_int32);
    }

    FGHOffers Catalog;
    FCatalogRows Rows;
    if (auto Error = Rows.Read(); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (auto Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    {
        const auto* Local = ResolveDefinition(A::Trade, 1012, Catalog, TEXT("A2"));
        if (!TestTrue(TEXT("本地收购限于指定星球，公共商品不受影响"),
            Local && !ResolveDefinition(A::Trade, 1012, Catalog, TEXT("C")) && !ResolveDefinition(A::Trade, 1012, Catalog, TEXT("A1")) &&
            !ResolveDefinition(A::Trade, 1012, Catalog) && ResolveDefinition(A::Trade, 1002, Catalog, TEXT("A2"))))
            return false;
        FAmounts StoneStock{};
        StoneStock[Stone] = 2;
        FGHInventorySnapshot Stock;
        Stock.Layout.Initialize(StoneStock);
        Stock.Revision = 1;
        int64 Coins = 0;
        TestTrue(TEXT("苔谷收购两份石材支付两星币"),
            GH::Economy::Exchange(Local, Stock, Coins, nullptr) == EGHResult::Success &&
            Stock.Quantity(Stone) == 0 && Coins == 2);
        auto Changed = Rows;
        Changed.Shops.FindByPredicate([](const auto& Row){ return Row.Id == 1012; })->PlanetId = TEXT("A1");
        FGHOffers Moved;
        TestTrue(TEXT("改变收购地点只更新商品版本"), BuildCatalog(Changed, Moved).IsEmpty() &&
            Catalog.Shops.Version != Moved.Shops.Version && Catalog.Recipes.Version == Moved.Recipes.Version &&
            Catalog.Facilities.Version == Moved.Facilities.Version && ResolveDefinition(A::Trade, 1012, Moved, TEXT("A1")));
    }
    {
        const auto Before = Catalog.Shops.Version;
        auto Market = Rows;
        // 低价异星购土、筛石、分选铁矿、冶炼后卖金属。逐项比较买卖价看不到该路径。
        for (auto& Shop : Market.Shops)
            if (Shop.Id == 1006) { Shop.UnitPrice = TEXT("1"); Shop.PlanetId = TEXT("A1"); }
        for (auto& Work : Market.Recipes)
            if (Work.Id == 2008) Work.Quantity = TEXT("4");
        TestTrue(TEXT("多步加工套利不发布任何半成品目录"), BuildCatalog(Market, Catalog).Contains(TEXT("Shops Id=1001")) &&
            Catalog.Shops.Version == Before && Catalog.Recipes.Find(2008)->Quantity.Constant == 2);
        Market = Rows;
        for (auto& Work : Market.Recipes)
            if (Work.Id == 2011) Work.Quantity = TEXT("2");
        TestTrue(TEXT("四木制三板、每板拆回两木会无成本增殖"), BuildCatalog(Market, Catalog).Contains(TEXT("循环")));
        for (auto& Work : Market.Recipes)
            if (Work.Id == 2011) Work.Product = TEXT("Plank");
        TestTrue(TEXT("投入一板得到两板也应拒绝"), BuildCatalog(Market, Catalog).Contains(TEXT("循环")));

        // 两地独立报价均合法，低价板材经免费航线到高价市场后产生差价。
        auto Low = Rows, High = Rows;
        for (auto& Shop : Low.Shops) if (Shop.Id == 1011) Shop.UnitPrice = TEXT("5");
        for (auto& Shop : High.Shops) if (Shop.Id == 1008) Shop.UnitPrice = TEXT("6");
        for (auto& Work : High.Recipes) if (Work.Id == 2006) Work.Enabled = TEXT("Off");
        FGHOffers Left, Right;
        const FMarket Markets[] = {{&Left, GH::Data::ParameterDefaults()}, {&Right, GH::Data::ParameterDefaults()}};
        TestTrue(TEXT("两地联查防止跨星转售套利"), BuildCatalog(Low, Left).IsEmpty() &&
            BuildCatalog(High, Right).IsEmpty() && CheckEconomy(Markets).Contains(TEXT("Shops Id=1008")));

        auto Equal = Rows;
        for (auto& Row : Equal.Shops) if (Row.Id == 1002) Row.UnitPrice = TEXT("4");
        for (auto& Row : Equal.Recipes) if (Row.Id == 2011) Row.Quantity = TEXT("4");
        for (auto& Row : Equal.RecipeInputs) if (Row.OwnerId == 2011) Row.Quantity = TEXT("3");
        TestTrue(TEXT("木材买卖同价，四木换三板再拆回四木恰好保本"), BuildCatalog(Equal, Left).IsEmpty());

        // 每步混入 2047 份单价 10 的砖块。最终每份金属仍赚 6 / 2048³ 星币。
        FGHOffers Tiny;
        for (int32 Id : {1005, 1003, 1001}) Tiny.Shops.Entries.Add(*Catalog.Shops.Find(Id));
        uint8 Feed = Wood;
        for (int32 Id : {2009, 2010, 2004})
        {
            auto& Work = Tiny.Recipes.Entries.Add_GetRef(*Catalog.Recipes.Find(Id));
            Work.Quantity.Constant = 2048;
            Work.Inputs[0].Item = Feed;
            Work.Inputs[0].Quantity.Constant = 1;
            Work.Inputs[1].Item = Brick;
            Work.Inputs[1].Quantity.Constant = 2047;
            Feed = Work.Material();
        }
        const FMarket Chain[] = {{&Tiny, GH::Data::ParameterDefaults()}};
        TestTrue(TEXT("不放过多步加工后的微小正收益"), CheckEconomy(Chain).Contains(TEXT("Shops Id=1001")));
        Tiny.Shops.Entries[0].UnitPrice.Constant = 10;
        TestTrue(TEXT("相同加工链恰好保本"), CheckEconomy(Chain).IsEmpty());
    }
    // 先核对完整目录。后续要注入重号、越界和额外工厂，只保留约定的基础条目。
    Rows.Shops.RemoveAll([](const auto& Row){ return Row.Id < 1001 || Row.Id > 1004; });
    Rows.Recipes.RemoveAll([](const auto& Row){ return Row.Id != 2001 && Row.Id != 2002; });
    Rows.RecipeInputs.RemoveAll([](const auto& Row){ return Row.OwnerId != 2001 && Row.OwnerId != 2002; });
    Rows.Facilities.RemoveAll([](const auto& Row){ return Row.Id != 8001; });
    Rows.FacilityCosts.RemoveAll([](const auto& Row){ return Row.OwnerId != 8001; });
    if (!TestTrue(TEXT("基础条目能独立加载"), BuildCatalog(Rows, Catalog).IsEmpty())) return false;
    const int32 TradeVersion = Catalog.Shops.Version;
    const int32 RecipeVersion = Catalog.Recipes.Version;
    const int32 FacilityVersion = Catalog.Facilities.Version;
    const int32 Count = Catalog.Shops.Entries.Num();
    TestTrue(TEXT("三份目录均有有效版本"), TradeVersion > 0 && RecipeVersion > 0 && FacilityVersion > 0);
    const auto Unchanged = [&]
    {
        return Catalog.Shops.Version == TradeVersion && Catalog.Recipes.Version == RecipeVersion &&
            Catalog.Facilities.Version == FacilityVersion;
    };
    if (!TestTrue(TEXT("主表和用料表均有数据"), Rows.Shops.Num() >= 2 && Rows.Recipes.Num() >= 2 &&
        !Rows.Facilities.IsEmpty() && Rows.RecipeInputs.Num() >= 2 && !Rows.FacilityCosts.IsEmpty())) return false;
    {
        auto Large = Rows;
        auto Offer = Rows.Shops[0];
        Offer.Enabled = TEXT("On");
        Offer.Id = 100000;
        for (int32 I = Count; I < GH::Data::PublicRows; ++I)
        {
            ++Offer.Id;
            Large.Shops.Add(Offer);
        }
        FGHOffers Published;
        TestTrue(TEXT("公开目录可填满"), BuildCatalog(Large, Published).IsEmpty() &&
            Published.Shops.Entries.Num() == GH::Data::PublicRows && Published.Recipes.Version == RecipeVersion &&
            Published.Facilities.Version == FacilityVersion);
        const int32 Before = Published.Shops.Version;
        ++Offer.Id;
        Large.Shops.Add(Offer);
        TestTrue(TEXT("越界保留原有目录"), BuildCatalog(Large, Published).Contains(TEXT("超过上限")) &&
            Published.Shops.Version == Before && !Published.Shops.Find(Offer.Id));
        Large.Shops.Last().Enabled = TEXT("Off");
        TestTrue(TEXT("停用条目不占联机名额"), BuildCatalog(Large, Published).IsEmpty() &&
            Published.Shops.Version == Before);
    }
    {
        FCatalogRows ShopsOnly;
        ShopsOnly.Shops = Rows.Shops;
        FGHOffers Published;
        TestTrue(TEXT("仅配置商店时不要求存在配方和设施"), BuildCatalog(ShopsOnly, Published).IsEmpty() &&
            Published.Shops.Version == TradeVersion && Published.Recipes.Entries.IsEmpty() &&
            Published.Facilities.Entries.IsEmpty());
        TestTrue(TEXT("三域同时缺失时不清空已发布内容"), !BuildCatalog(FCatalogRows{}, Published).IsEmpty() &&
            Published.Shops.Version == TradeVersion && Published.Shops.Entries.Num() == Count);
    }
    Rows.Shops.Swap(0, 1);
    Rows.RecipeInputs.Swap(0, 1);
    TestTrue(TEXT("重排不改变定义和版本"), BuildCatalog(Rows, Catalog).IsEmpty() &&
        Unchanged() && Catalog.Recipes.Find(2001) != nullptr);
    const auto Invalid = [&](const TCHAR* Field, auto Change)
    {
        auto Copy = Rows;
        Change(Copy);
        const FString Reason = BuildCatalog(Copy, Catalog);
        TestTrue(*FString::Printf(TEXT("配置错误定位到 %s，保留已发布目录，实际诊断 %s"), Field, *Reason),
            Reason.Contains(Field) && Reason.Contains(TEXT("Id=")) &&
            Unchanged() && Catalog.Shops.Entries.Num() == Count && !Catalog.Shops.Find(9001));
    };
    Invalid(TEXT("Id 非正或重复"), [](auto& R){ R.Shops[0].Id = R.Shops[1].Id; });
    Invalid(TEXT("Id 非正或重复"), [](auto& R){ R.Recipes[0].Id = R.Recipes[1].Id; });
    Invalid(TEXT("Id 非正或重复"), [](auto& R){ R.Facilities.Add(FGHFacilityRow(R.Facilities[0])); });
    Invalid(TEXT("Item"), [](auto& R){ R.Shops[0].Item = TEXT("BadItem"); });
    Invalid(TEXT("UnitPrice"), [](auto& R){ R.Shops[0].UnitPrice = TEXT("Crafting.OrderWood"); });
    Invalid(TEXT("UnitPrice"), [](auto& R)
    {
        for (auto& Shop : R.Shops) if (Shop.Id == 1002) Shop.UnitPrice = TEXT("Economy.SellMetalPrice");
    });
    Invalid(TEXT("Quantity"), [](auto& R)
    {
        for (auto& Shop : R.Shops) if (Shop.Id == 1001) Shop.Quantity = TEXT("Economy.SellWoodCount");
    });
    Invalid(TEXT("Quantity"), [](auto& R){ R.Shops[0].Quantity = TEXT("0"); });
    Invalid(TEXT("Quantity"), [](auto& R){ R.Shops[0].Quantity.Reset(); R.Shops[0].UnitPrice.Reset(); });
    Invalid(TEXT("UnitPrice"), [](auto& R){ R.Shops[0].UnitPrice = TEXT("9223372036854775807"); });
    Invalid(TEXT("Station"), [](auto& R){ R.Shops[0].Station = TEXT("Mill"); });
    Invalid(TEXT("PlanetId"), [](auto& R){ R.Shops[0].PlanetId = TEXT("a2"); });
    Invalid(TEXT("PlanetId"), [](auto& R){ R.Shops[0].PlanetId = TEXT("Unknown"); });
    Invalid(TEXT("Kind"), [](auto& R){ R.Shops[0].Kind = TEXT("Skip"); });
    Invalid(TEXT("Enabled"), [](auto& R){ R.Recipes[0].Enabled = TEXT("?"); });
    Invalid(TEXT("Behavior"), [](auto& R){ R.Facilities[0].Behavior = TEXT("Other"); });
    Invalid(TEXT("Station"), [](auto& R){ R.Facilities[0].Station = TEXT("Camp"); });
    Invalid(TEXT("Quantity"), [](auto& R)
    {
        for (auto& Cost : R.FacilityCosts) if (Cost.OwnerId == 8001) Cost.Material = TEXT("Metal");
    });
    Invalid(TEXT("Material 重复"), [](auto& R){ R.FacilityCosts.Add(FGHMaterialCostRow(R.FacilityCosts[0])); });
    Invalid(TEXT("Material 重复"), [](auto& R){ R.RecipeInputs.Add(FGHMaterialCostRow(R.RecipeInputs[0])); });
    Invalid(TEXT("OwnerId 未定义"), [](auto& R){ R.RecipeInputs[0].OwnerId = 9999; });
    Invalid(TEXT("OwnerId 未定义"), [](auto& R){ R.FacilityCosts[0].OwnerId = R.Recipes[0].Id; });
    Invalid(TEXT("缺少材料"), [](auto& R){ R.RecipeInputs.Reset(); });
    Invalid(TEXT("缺少材料"), [](auto& R){ R.FacilityCosts.Reset(); });
    Invalid(TEXT("Material 未知"), [](auto& R){ R.RecipeInputs[0].Material = TEXT("Missing"); });
    Invalid(TEXT("Shops.Quantity"), [](auto& R)
    {
        auto Offer = R.Shops[0];
        Offer.Id = 9001;
        Offer.Item = TEXT("Wood");
        Offer.Quantity = TEXT("1001");
        Offer.UnitPrice = TEXT("1");
        R.Shops.Add(Offer);
    });
    Invalid(TEXT("RecipeInputs.Quantity"), [](auto& R)
    {
        for (auto& Cost : R.RecipeInputs)
            if (MaterialIndex(Cost.Material) == Wood) Cost.Quantity = TEXT("1001");
    });
    Invalid(TEXT("FacilityCosts.Quantity"), [](auto& R)
    {
        for (auto& Cost : R.FacilityCosts)
            if (MaterialIndex(Cost.Material) == Wood) Cost.Quantity = TEXT("1001");
    });
    Invalid(TEXT("Recipes.Quantity"), [](auto& R)
    {
        // 不依赖正式表是否配置了回收木材的工单。
        auto Recipe = R.Recipes[0];
        Recipe.Id = 9001;
        Recipe.Kind = TEXT("Work");
        Recipe.Station = TEXT("Mill");
        Recipe.Product = TEXT("Wood");
        Recipe.DurationMs = TEXT("1000");
        Recipe.Quantity = TEXT("1001");
        R.Recipes.Add(Recipe);
        auto& Input = R.RecipeInputs.AddDefaulted_GetRef();
        Input.OwnerId = Recipe.Id;
        Input.Material = TEXT("Plank");
        Input.Quantity = TEXT("1");
    });

    // 直接在行副本上修改，不依赖 DataTable 的遍历次序。
    const auto WorkRow = [](auto& R) -> FGHRecipeRow&
    {
        return *R.Recipes.FindByPredicate([](const auto& Row){ return Row.Id == 2001; });
    };
    const auto Craft = [](auto& R) -> FGHRecipeRow&
    {
        return *R.Recipes.FindByPredicate([](const auto& Row){ return Row.Id == 2002; });
    };
    if (!TestTrue(TEXT("默认生产和制作指令存在"), Catalog.Recipes.Find(2001) && Catalog.Recipes.Find(2002))) return false;
    const auto* Product = GH::Pack::FindItem(Craft(Rows).Product);
    TestTrue(TEXT("商品、工单和装备发布稳定物品编号，设施没有产物"),
        Catalog.Shops.Find(1001) && Catalog.Shops.Find(1001)->ProductId == int32(GH::Pack::EEntry::Metal) &&
        Catalog.Recipes.Find(2001)->ProductId == int32(GH::Pack::EEntry::Plank) &&
        Catalog.Recipes.Find(2001)->Material() == Plank &&
        Product && Catalog.Recipes.Find(2002)->ProductId == int32(Product->Entry) &&
        Catalog.Recipes.Find(2002)->Material() == ResourceCount &&
        Catalog.Facilities.Find(8001) && Catalog.Facilities.Find(8001)->ProductId == INDEX_NONE);
    Invalid(TEXT("Product"), [&](auto& R){ WorkRow(R).Product = Craft(R).Product; });
    Invalid(TEXT("Product"), [&](auto& R){ Craft(R).Product = TEXT("Metal"); });
    Invalid(TEXT("Product"), [&](auto& R){ Craft(R).Product = TEXT("41"); });
    Invalid(TEXT("Item"), [](auto& R){ R.Shops[0].Item = TEXT("256"); });
    Invalid(TEXT("Product"), [&](auto& R){ Craft(R).Product = TEXT("Unknown"); });
    Invalid(TEXT("Item"), [&](auto& R){ R.Shops[0].Item = Craft(R).Product; });
    Invalid(TEXT("Material 未知"), [&](auto& R){ R.FacilityCosts[0].Material = Craft(R).Product; });
    Invalid(TEXT("Quantity"), [&](auto& R){ WorkRow(R).Product = TEXT("Brick"); });
    Invalid(TEXT("Station"), [&](auto& R){ WorkRow(R).Station = TEXT("1001"); });
    Invalid(TEXT("Station"), [&](auto& R){ WorkRow(R).Station = TEXT("9999"); });
    Invalid(TEXT("DurationMs"), [&](auto& R){ WorkRow(R).DurationMs = TEXT("1"); });
    Invalid(TEXT("DurationMs"), [&](auto& R){ WorkRow(R).DurationMs = TEXT("crafting.orderdurationms"); });
    Invalid(TEXT("Quantity"), [&](auto& R){ Craft(R).Quantity = TEXT("2"); });
    Invalid(TEXT("Kind/Item"), [&](auto& R){ WorkRow(R).Product = TEXT("Brick"); WorkRow(R).Quantity = TEXT("1"); WorkRow(R).DurationMs = TEXT("10"); });
    Invalid(TEXT("Kind/Item"), [&](auto& R){ WorkRow(R).Station = TEXT("8001"); });
    {
        auto Shared = Rows;
        auto Shop = Rows.Shops[0];
        Shop.Id = 8001;
        Shop.Enabled = TEXT("On");
        Shared.Shops.Add(Shop);
        auto Recipe = WorkRow(Rows);
        Recipe.Id = 8001;
        Shared.Recipes.Add(Recipe);
        for (auto Cost : Rows.RecipeInputs)
            if (Cost.OwnerId == 2001)
            {
                Cost.OwnerId = Recipe.Id;
                Shared.RecipeInputs.Add(Cost);
            }
        FGHOffers Published;
        if (!TestTrue(TEXT("跨域同号由操作定位，材料明细不串单"), BuildCatalog(Shared, Published).IsEmpty() &&
            Published.Shops.Version != TradeVersion && Published.Recipes.Version != RecipeVersion &&
            Published.Facilities.Version == FacilityVersion &&
            ResolveDefinition(A::Trade, 8001, Published) && ResolveDefinition(A::StartRecipe, 8001, Published) &&
            ResolveDefinition(A::BuildMill, 8001, Published) && !ResolveDefinition(A::CraftRecipe, 8001, Published) &&
            Published.Shops.Find(8001)->Inputs.IsEmpty() && Published.Recipes.Find(8001)->Inputs.Num() == 1 &&
            Published.Facilities.Find(8001)->Inputs.Num() == 1)) return false;
        const int32 Before = Published.Shops.Version;
        auto Mixed = Rows;
        Mixed.Shops[0].Item = TEXT("Unknown");
        TestTrue(TEXT("商品错误只保留旧商品，合法配方仍独立更新"),
            BuildCatalog(Mixed, Published).Contains(TEXT("Item")) && Published.Shops.Version == Before &&
            Published.Shops.Find(8001) && Published.Recipes.Version == RecipeVersion &&
            !Published.Recipes.Find(8001) && Published.Facilities.Version == FacilityVersion);
        Mixed = Shared;
        Mixed.Shops = Rows.Shops;
        Mixed.RecipeError = TEXT("RecipeInputs 无法读取");
        TestTrue(TEXT("配方源表缺失时，忽略残留配方行，商品仍可发布"),
            BuildCatalog(Mixed, Published).Contains(TEXT("RecipeInputs")) && Published.Recipes.Version == RecipeVersion &&
            !Published.Recipes.Find(8001) && Published.Shops.Version == TradeVersion && !Published.Shops.Find(8001) &&
            Published.Facilities.Version == FacilityVersion);
    }
    for (const auto& Offer : Rows.Shops)
    {
        if (Offer.Id < 1001 || Offer.Id > 1004) continue;
        Invalid(TEXT("Kind/Item"), [&](auto& R)
        {
            auto& Row = *R.Shops.FindByPredicate([&](const auto& Other){ return Other.Id == Offer.Id; });
            Row.Enabled = TEXT("Off");
            Row.Kind = Row.Kind == TEXT("Buy") ? TEXT("Sell") : TEXT("Buy");
            Row.Quantity = Row.UnitPrice = TEXT("1");
        });
    }
    auto Extra = Rows.Shops[0];
    Extra.Id = 9001;
    Extra.Enabled = TEXT("Off");
    Rows.Shops.Add(Extra);
    TestTrue(TEXT("未启用的项目不可选也不改变报价"), BuildCatalog(Rows, Catalog).IsEmpty() &&
        !Catalog.Shops.Find(9001) && Unchanged());

    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    FAmounts Initial{};
    Initial[Wood] = 4;
    Initial[Metal] = 2;
    Initial[Plank] = 1;
    FGHInventorySnapshot Stock;
    Stock.Layout.Initialize(Initial);
    Stock.Chest.Init(0, MaterialCount());
    Stock.Revision = 1;
    FGHOffer InvalidProduct;
    InvalidProduct.Quantity.Constant = InvalidProduct.UnitPrice.Constant = 1;
    for (int32 Id : {int32(INDEX_NONE), 256, int32(GH::Pack::EEntry::Helmet)})
    {
        InvalidProduct.ProductId = Id;
        TestFalse(TEXT("无效编号和不能堆叠的装备不生成材料报价"), !!GH::Economy::Price(&InvalidProduct, World));
    }
    for (const auto Action : {A::Trade, A::StartRecipe, A::CraftRecipe, A::BuildMill})
        TestFalse(TEXT("目录操作必须明确指定编号"), !!ResolveDefinition(Action, 0, Catalog));
    struct FCase { int32 Id; EResource Item; int32 Amount; int64 Coins; };
    const FCase Cases[] = {
        {1001, Metal, -2, 20}, {1002, Wood, -2, 4},
        {1003, Brick, 1, -10}, {1004, Metal, 1, -15}
    };
    for (const FCase& Offer : Cases)
    {
        const auto* Line = ResolveDefinition(A::Trade, Offer.Id, Catalog);
        const auto Quote = GH::Economy::Price(Line, World);
        TestTrue(TEXT("交易报价与定义相符"), Quote && Quote->Item == Offer.Item &&
            Quote->Coins == Offer.Coins && Quote->Quantity == Offer.Amount);
        FGHInventorySnapshot Bag = Stock;
        int64 Balance = 100;
        TestTrue(TEXT("单次提交库存和余额"), GH::Economy::Exchange(Line, Bag, Balance, World) == EGHResult::Success &&
            Balance == 100 + Offer.Coins && Bag.Quantity(Offer.Item) == Stock.Quantity(Offer.Item) + Offer.Amount &&
            Bag.Revision == Stock.Revision + 1 && Bag.Layout.Version == Stock.Layout.Version + 1);
    }
    TestFalse(TEXT("工单不接受商品编号"), !!ResolveDefinition(A::StartRecipe, 1004, Catalog));
    TestFalse(TEXT("交易不接受工单编号"), !!ResolveDefinition(A::Trade, 2001, Catalog));
    TestFalse(TEXT("即时制作不接受工单编号"), !!ResolveDefinition(A::CraftRecipe, 2001, Catalog));
    auto Bag = Stock;
    FGHProductionOrder Basic;
    const auto* Boards = ResolveDefinition(A::StartRecipe, 2001, Catalog);
    const auto* Gear = ResolveDefinition(A::CraftRecipe, 2002, Catalog);
    TestTrue(TEXT("工单不能按即时制作扣料，装备不能开工"), GH::Production::Recipe(Boards, Bag, World) == EGHResult::Invalid &&
        GH::Production::StartOrder(Gear, 0, Bag, Basic, World) == EGHResult::Invalid &&
        FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Bag, &Stock, 0));
    {
        using GH::Production::PlanOrder;
        using R = EGHResult;
        auto Candidate = Stock;
        FGHProductionOrder Job;
        FAmounts Changes{};
        Changes[Wood] = 1 - Stock.Quantity(Wood);
        if (!TestTrue(TEXT("只有一份木材时开工预览与执行均拒绝"),
            Candidate.PlanMaterials(Changes) == EChange::Success &&
            PlanOrder(A::StartRecipe, Boards, 0, Candidate, Job, World) == R::Missing &&
            Candidate.Quantity(Wood) == 1 && Job.Id == 0)) return false;
        Candidate = Stock;
        Job.Id = MAX_int32;
        TestTrue(TEXT("工单编号耗尽不扣料"), PlanOrder(A::StartRecipe, Boards, 0, Candidate, Job, World) == R::Busy &&
            Candidate.Revision == Stock.Revision);
        Job.Id = 0;
        TestTrue(TEXT("预览只改候选副本"), PlanOrder(A::StartRecipe, Boards, 0, Candidate, Job, World) == R::Success &&
            Job.Id == 1 && Basic.Id == 0 && Bag.Quantity(Wood) == 4 && Bag.Revision == Stock.Revision);
        Job.Stage = EGHOrder::Ready;
        Changes = {};
        Changes[Plank] = Candidate.Limit(Plank) - Candidate.Quantity(Plank);
        if (!TestTrue(TEXT("加工期间装满木板"), Candidate.PlanMaterials(Changes) == EChange::Success)) return false;
        const int32 BeforeCollect = Candidate.Revision;
        TestTrue(TEXT("成品达到上限时不可领，腾出容量后按原工单领取"),
            PlanOrder(A::Collect, nullptr, 0, Candidate, Job, World) == R::NoRoom &&
            Job.Stage == EGHOrder::Ready && Candidate.Revision == BeforeCollect);
        Changes[Plank] = -1;
        if (!TestTrue(TEXT("取走一份木板"), Candidate.PlanMaterials(Changes) == EChange::Success)) return false;
        TestTrue(TEXT("恢复容量后可领且不能重复领"),
            PlanOrder(A::Collect, nullptr, 0, Candidate, Job, World) == R::Success &&
            PlanOrder(A::Collect, nullptr, 0, Candidate, Job, World) == R::NotReady);
    }
    TestTrue(TEXT("木板开工后扣料，记录产量和时长"), GH::Production::StartOrder(Boards, 0, Bag, Basic, World) == EGHResult::Success &&
        Basic.Id == 1 && Basic.Produced(Plank) == 1 && Basic.DurationMs == 3000 && Bag.Quantity(Wood) == 2 && Bag.Quantity(Plank) == 1);
    TestTrue(TEXT("背包按原配方生成实例"), Gear && !Gear->DurationMs.Get(World) &&
        GH::Production::Recipe(Gear, Bag, World) == EGHResult::Success && Bag.Layout.Has(GH::Pack::EEntry(Gear->ProductId)) &&
        Bag.Quantity(Plank) == 0 && Bag.Quantity(Metal) == 1);
    const auto Before = Bag;
    int64 Balance = 0;
    TestTrue(TEXT("余额不足不扣款"), GH::Economy::Exchange(Catalog.Shops.Find(1004), Bag, Balance, World) == EGHResult::Funds && !Balance);
    TestTrue(TEXT("卖出时缺料不入账"), GH::Economy::Exchange(Catalog.Shops.Find(1001), Bag, Balance, World) == EGHResult::Missing && !Balance);
    Balance = MAX_int64;
    TestTrue(TEXT("卖出溢出不扣料"), GH::Economy::Exchange(Catalog.Shops.Find(1002), Bag, Balance, World) == EGHResult::WalletLimit && Balance == MAX_int64);
    Balance = -1;
    TestTrue(TEXT("非法余额拒绝交易"), GH::Economy::Exchange(Catalog.Shops.Find(1002), Bag, Balance, World) == EGHResult::Invalid && Balance == -1);
    TestTrue(TEXT("重复制作拒绝"), GH::Production::Recipe(Gear, Bag, World) == EGHResult::Already);
    TestTrue(TEXT("拒绝后库存和布局保持不变"),
        FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Bag, &Before, 0));

    // 使用和双端用例相同的 CSV 再增加一项建造成本和一个同料加工工单。
    using GH::Data::AppendFixture;
    if (!TestTrue(TEXT("导入专用工单和设施 CSV"),
        AppendFixture(TEXT("FacilityVariant/Recipes"), Rows.Recipes).IsEmpty() &&
        AppendFixture(TEXT("FacilityVariant/RecipeInputs"), Rows.RecipeInputs).IsEmpty() &&
        AppendFixture(TEXT("FacilityVariant/Facilities"), Rows.Facilities).IsEmpty() &&
        AppendFixture(TEXT("FacilityVariant/FacilityCosts"), Rows.FacilityCosts).IsEmpty())) return false;
    Rows.Facilities.Last().Enabled = TEXT("Off");
    TestTrue(TEXT("启用的工单不可引用停用设施"), BuildCatalog(Rows, Catalog).Contains(TEXT("Station")) &&
        Unchanged());
    Rows.Facilities.Last().Enabled = TEXT("On");
    for (auto& Cost : Rows.RecipeInputs)
        if (Cost.OwnerId == 2097 && Cost.Material == TEXT("Metal")) Cost.Quantity = TEXT("2");
    auto& MetalCost = Rows.FacilityCosts.AddDefaulted_GetRef();
    MetalCost.OwnerId = 8091;
    MetalCost.Material = TEXT("Metal");
    MetalCost.Quantity = TEXT("1");
    auto SameItem = WorkRow(Rows);
    SameItem.Id = 2098;
    SameItem.Product = TEXT("Wood");
    SameItem.Quantity = TEXT("3");
    SameItem.DurationMs = TEXT("1000");
    Rows.Recipes.Add(SameItem);
    auto& WoodCost = Rows.RecipeInputs.AddDefaulted_GetRef();
    WoodCost.OwnerId = 2098;
    WoodCost.Material = TEXT("Wood");
    WoodCost.Quantity = TEXT("2");
    TestTrue(TEXT("工单可前向引用新设施"), BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Shops.Version == TradeVersion &&
        Catalog.Recipes.Version != RecipeVersion && Catalog.Facilities.Version != FacilityVersion);
    {
        auto InvalidUpdate = Rows;
        InvalidUpdate.Facilities.Last().Enabled = TEXT("Off");
        TestTrue(TEXT("失败的更新不能让保留的旧配方失去对应设施"),
            BuildCatalog(InvalidUpdate, Catalog).Contains(TEXT("Station")) &&
            Catalog.Recipes.Find(2097) && Catalog.Facilities.Find(8091));
    }
    TestFalse(TEXT("设施请求不可冒用工单编号"), !!ResolveDefinition(A::BuildMill, 2097, Catalog));
    Bag = Stock;
    TestTrue(TEXT("默认锯木厂费用与调参一致"), GH::Production::Recipe(ResolveDefinition(A::BuildMill, 8001, Catalog), Bag, World) ==
        EGHResult::Success && !Bag.Quantity(Wood) && Bag.Quantity(Metal) == 2);
    Bag = Stock;
    TestTrue(TEXT("设施材料合并扣费"), GH::Production::Recipe(ResolveDefinition(A::BuildMill, 8091, Catalog), Bag, World) ==
        EGHResult::Success && Bag.Quantity(Wood) == 2 && Bag.Quantity(Metal) == 1 && Bag.Revision == 2);
    FGHProductionOrder Order;
    const auto* Work = Catalog.Recipes.Find(2097);
    {
        // 扣料后木材和金属都还有剩余，砖块须另占一格。
        auto Full = Stock;
        auto Counts = Initial;
        Counts[Metal] = 3;
        Counts[Soil] = GH::Pack::Cells;
        Full.Layout.Initialize(Counts);
        const int32 From = Full.Layout.Slots.IndexOfByPredicate([](const auto& Cell)
            { return Cell.Item() == GH::Pack::EEntry::Soil; });
        while (Full.Layout.FreeSlot() != INDEX_NONE)
            if (!TestTrue(TEXT("拆堆至满格"),
                Full.MoveSlot(From, Full.Layout.FreeSlot(), 1, Full.Layout.Version) == EChange::Success)) return false;
        Full.Layout.Version = LastRegularVersion - 1;
        const auto Old = Full;
        TestTrue(TEXT("开工后将无法腾格，拒绝扣料和创建工单"),
            GH::Production::StartOrder(Work, 8091, Full, Order, World) == EGHResult::DeliveryBlocked &&
            FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Full, &Old, 0) &&
            Order.Stage == EGHOrder::Idle && Order.Inputs.IsEmpty());
        --Full.Layout.Version;
        FGHProductionOrder Pending;
        if (!TestTrue(TEXT("还可腾一格时允许开工"),
            GH::Production::StartOrder(Work, 8091, Full, Pending, World) == EGHResult::Success)) return false;
        FGHInventoryReservation Grants;
        GH::Production::ReserveOrder(Grants, Pending);
        TestTrue(TEXT("整理后使用保留的交付版本"),
            Full.Layout.Sort(Full.Layout.Version) == EChange::Success && Full.Layout.Version == LastRegularVersion &&
            Grants.Check(Full) == GH::Inventory::EChange::Success);
        Pending.Stage = EGHOrder::Ready;
        TestTrue(TEXT("最后一版只领取一次"), GH::Production::CollectOrder(Pending, Full) == EGHResult::Success &&
            Full.Layout.Version == MAX_int32 && Full.Quantity(Brick) == 2 &&
            GH::Production::CollectOrder(Pending, Full) == EGHResult::NotReady);
    }
    TestTrue(TEXT("营地和其他设施不能办理专用工单"), GH::Production::StartOrder(Work, 0, Bag, Order, World) == EGHResult::Invalid &&
        GH::Production::StartOrder(Work, 8001, Bag, Order, World) == EGHResult::Invalid);
    TestTrue(TEXT("缺一项原料不扣费、不建单"), GH::Production::StartOrder(Work, 8091, Bag, Order, World) == EGHResult::Missing &&
        Bag.Quantity(Wood) == 2 && Bag.Revision == 2 && Order.Inputs.IsEmpty());
    Bag = Stock;
    TestTrue(TEXT("多材料扣费与产物同时封存"), GH::Production::StartOrder(Work, 8091, Bag, Order, World) == EGHResult::Success &&
        Bag.Quantity(Wood) == 3 && Bag.Quantity(Metal) == 0 && Bag.Quantity(Brick) == 0 &&
        Order.Consumed(Wood) == 1 && Order.Consumed(Metal) == 2 && Order.Produced(Brick) == 2 &&
        Order.FacilityId == 8091 && Order.DefinitionId == 2097 && Order.DurationMs == 2000);
    TestTrue(TEXT("工单已占用时不能重复开工或提前领取"), Order.Stage == EGHOrder::Running &&
        GH::Production::StartOrder(Work, 8091, Bag, Order, World) == EGHResult::Busy &&
        GH::Production::CollectOrder(Order, Bag) == EGHResult::NotReady && Bag.Revision == 2 && Order.Stage == EGHOrder::Running);
    TestTrue(TEXT("加工期间同时保护原料和成品容量"), !GH::Production::OrderFits(Order, Metal, 1) &&
        !GH::Production::OrderFits(Order, Brick, 1) && GH::Production::OrderFits(Order, Brick, 2));
    Order.Stage = EGHOrder::Refund;
    Bag.MaterialLimit = 1;
    TestTrue(TEXT("退款容量不足时一项也不入包"), GH::Production::OrderFits(Order, Brick, 1) && !GH::Production::OrderFits(Order, Metal, 1) &&
        GH::Production::CollectOrder(Order, Bag) == EGHResult::NoRoom && Bag.Quantity(Wood) == 3 && !Bag.Quantity(Metal) && Bag.Revision == 2);
    Bag.MaterialLimit = 2;
    auto Returned = Bag;
    const auto Original = Stock.Layout.Materials();
    TestTrue(TEXT("恢复容量后整单退款"), GH::Production::CollectOrder(Order, Returned) == EGHResult::Success &&
        Order.Stage == EGHOrder::Collected && Original && Returned.Layout.Materials() == Original);
    Order.Stage = EGHOrder::Ready;
    TestTrue(TEXT("完工时只保护成品并按快照入包"), GH::Production::OrderFits(Order, Metal, 1) && !GH::Production::OrderFits(Order, Brick, 1) &&
        GH::Production::CollectOrder(Order, Bag) == EGHResult::Success && Bag.Quantity(Brick) == 2 && Bag.Quantity(Metal) == 0);
    TestTrue(TEXT("同一工单只能领取一次"), Order.Stage == EGHOrder::Collected &&
        GH::Production::CollectOrder(Order, Bag) == EGHResult::NotReady && Bag.Revision == 3 && Bag.Quantity(Brick) == 2);
    Bag = Stock;
    Bag.WoodLimit = 4;
    TestTrue(TEXT("同料加工按扣费后容量检查，超限不扣费"), GH::Production::StartOrder(Catalog.Recipes.Find(2098), 0, Bag, Order, World)
        == EGHResult::NoRoom && Bag.Revision == Stock.Revision &&
        FGHBagLayout::StaticStruct()->CompareScriptStruct(&Bag.Layout, &Stock.Layout, 0) && Order.DefinitionId == 2097 &&
        Order.Stage == EGHOrder::Collected && Order.Produced(Brick) == 2);
    Bag.WoodLimit = 5;
    TestTrue(TEXT("同料加工先扣全量投入，不提前净额结算"), GH::Production::StartOrder(Catalog.Recipes.Find(2098), 0, Bag, Order, World)
        == EGHResult::Success && Bag.Quantity(Wood) == 2 && Order.Consumed(Wood) == 2 && Order.Produced(Wood) == 3 &&
        !Order.Consumed(Metal) && !Order.Produced(Brick));
    Order.Stage = EGHOrder::Ready;
    TestTrue(TEXT("同料加工领取全部产量"), GH::Production::CollectOrder(Order, Bag) == EGHResult::Success && Bag.Quantity(Wood) == 5);
    World->DestroyWorld(false);
    return true;
}
#endif
