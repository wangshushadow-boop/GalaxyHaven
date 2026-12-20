#include "Journey/GHJourneyRules.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJourneyCatalogTest, "GalaxyHaven.Journey.CatalogRules",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHJourneyCatalogTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Journey;
    using A = EGHAction;

    FGHJourneyCatalog Catalog;
    auto Rows = GetDefault<UGHJourneySettings>()->Entries;
    const FString Error = BuildCatalog(Rows, Catalog);
    if (!Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("目录版本有效"), Catalog.Version > 0);
    const int32 Version = Catalog.Version;
    const int32 Count = Catalog.Entries.Num();
    if (Rows.Num() < 2) return false;
    Rows.Swap(0, 1);
    TestTrue(TEXT("重排不改变定义和版本"), BuildCatalog(Rows, Catalog).IsEmpty() &&
        Catalog.Version == Version && Catalog.Find(DefaultId(A::Start)) != nullptr);
    const auto Invalid = [this, &Rows, &Catalog, Version, Count](const TCHAR* Extra, const TCHAR* Field)
    {
        auto Copy = Rows;
        Copy.Add(Extra);
        const FString Reason = BuildCatalog(Copy, Catalog);
        TestTrue(*FString::Printf(TEXT("配置错误定位到 %s，保留已发布目录 %s"), Field, Extra),
            Reason.Contains(Field) && Reason.Contains(TEXT("GHJourneySettings")) &&
            Catalog.Version == Version && Catalog.Entries.Num() == Count && !Catalog.Find(9001));
    };
    Invalid(*Rows[0], TEXT("Id"));
    Invalid(TEXT("9001|1|On|Buy|Camp|测试|BadItem|1|7"), TEXT("Item"));
    Invalid(TEXT("9001|1|On|Buy|Camp|测试|Wood|1|Crafting.OrderWood"), TEXT("UnitPrice"));
    Invalid(TEXT("9001|1|On|Sell|Camp|测试|Wood|0|7"), TEXT("Quantity"));
    Invalid(TEXT("9001|1|On|Buy|Camp|测试|Wood|1|9223372036854775807"), TEXT("UnitPrice"));
    Invalid(TEXT("9001|1|On|Buy|Mill|测试|Wood|1|2"), TEXT("Station"));
    Invalid(TEXT("9001|1|On|Skip|Camp|测试|Wood|1|2"), TEXT("Kind"));
    Invalid(TEXT("9001|1|On|Work|Mill|测试|Plank|2|1000|Metal=Crafting.OrderWood"), TEXT("Inputs"));
    Invalid(TEXT("9001|1|On|Work|Mill|测试|Brick|Crafting.OrderPlanks|1000|Metal=1"), TEXT("Quantity"));
    Invalid(TEXT("9001|1|On|Work|Mill|测试|SurveyPack|2|1000|Wood=1"), TEXT("Item"));
    Invalid(TEXT("9001|1|On|Work|1001|测试|Plank|1|1000|Wood=1"), TEXT("Station"));
    Invalid(TEXT("9001|1|On|Work|9999|测试|Plank|1|1000|Wood=1"), TEXT("Station"));
    Invalid(TEXT("9001|1|On|Facility|Camp|测试|Mill|1|-|Wood=1"), TEXT("Station"));
    Invalid(TEXT("9001|1|On|Facility|Foundation|测试|Other|1|-|Wood=1"), TEXT("Item"));
    Invalid(TEXT("9001|1|On|Facility|Foundation|测试|Mill|1|-|Metal=Crafting.MillWood"), TEXT("Inputs"));
    Invalid(TEXT("9001|1|On|Facility|Foundation|测试|Mill|1|-|Wood=1,Wood=1"), TEXT("Inputs"));
    Invalid(TEXT("9001|1|On|Work|Mill|测试|Plank|2|1000|Wood=1,Wood=1"), TEXT("Inputs"));
    Invalid(TEXT("9001|1|On|Work|Mill|测试|Plank|2|1000|"), TEXT("Inputs"));
    Invalid(TEXT("9001|1|On|Work|Mill|测试|Plank|2|1|Wood=2"), TEXT("DurationMs"));
    Invalid(TEXT("9001|1|On|Craft|Portable|测试|SurveyPack|2|-|Metal=1"), TEXT("Quantity"));
    // 每次只解析一行，避免重复编号检查掩盖固定条目的身份错误。
    const auto Reassigned = [this, &Catalog, Version, Count](A Action, const TCHAR* Fields)
    {
        const int32 Id = DefaultId(Action);
        const FString Row = FString::Printf(TEXT("%d|1|%s"), Id, Fields);
        const FString Reason = BuildCatalog(MakeArrayView(&Row, 1), Catalog);
        TestTrue(*FString::Printf(TEXT("拒绝改用固定编号 %d，保留旧条目"), Id),
            Reason.Contains(FString::Printf(TEXT("Id=%d"), Id)) && Reason.Contains(TEXT("Kind/Item")) &&
            Catalog.Version == Version && Catalog.Entries.Num() == Count && ResolveDefinition(Action, Id, Catalog));
    };
    Reassigned(A::SellMetal, TEXT("On|Buy|Camp|出售金属|Metal|1|10"));
    Reassigned(A::SellWood, TEXT("Off|Sell|Camp|出售木材|Metal|2|2"));
    Reassigned(A::BuyBrick, TEXT("On|Sell|Camp|买入砖块|Brick|1|10"));
    Reassigned(A::BuyMetal, TEXT("On|Buy|Camp|买入金属|Wood|1|Economy.BuyMetalPrice"));
    Reassigned(A::Start, TEXT("On|Craft|Portable|测试|SurveyPack|1|-|Metal=1"));
    Reassigned(A::Craft, TEXT("On|Work|Mill|测试|Plank|1|1000|Wood=2"));
    Reassigned(A::Start, TEXT("On|Work|Mill|测试|Brick|1|1000|Wood=2"));
    Reassigned(A::BuildMill, TEXT("On|Work|Mill|测试|Plank|1|1000|Wood=2"));
    Rows.Add(TEXT("9001|1|Off|Buy|Camp|测试|Wood|1|7"));
    TestTrue(TEXT("未启用的项目不可选"), BuildCatalog(Rows, Catalog).IsEmpty() && !Catalog.Find(9001));

    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    FGHInventorySnapshot Stock;
    Stock.Bag.Init(0, ResourceCount);
    Stock.Chest.Init(0, ResourceCount);
    Stock.Bag[Wood] = 4;
    Stock.Bag[Metal] = 2;
    Stock.Bag[Plank] = 1;
    Stock.Layout.Initialize(Stock.Bag);
    Stock.Revision = 1;
    struct FCase { A Command; EResource Item; int32 Amount; int64 Coins; };
    const FCase Cases[] = {
        {A::SellMetal, Metal, -2, 20}, {A::SellWood, Wood, -2, 4},
        {A::BuyBrick, Brick, 1, -10}, {A::BuyMetal, Metal, 1, -15}
    };
    for (const FCase& Offer : Cases)
    {
        const int32 Id = DefaultId(Offer.Command);
        const auto* Line = ResolveDefinition(Offer.Command, Id, Catalog);
        const auto Quote = Price(Line, World);
        TestTrue(TEXT("原指令报价与定义相符"), Quote && Quote->Item == Offer.Item &&
            Quote->Coins == Offer.Coins && Quote->Quantity == Offer.Amount);
        FGHInventorySnapshot Bag = Stock;
        int64 Balance = 100;
        TestTrue(TEXT("单次提交库存和余额"), Exchange(Line, Bag, Balance, World) == EGHResult::Success &&
            Balance == 100 + Offer.Coins && Bag.Quantity(Offer.Item) == Stock.Quantity(Offer.Item) + Offer.Amount &&
            Bag.Revision == Stock.Revision + 1 && Bag.Layout.Version == Stock.Layout.Version + 1);
    }
    TestFalse(TEXT("旧指令不接受其他条目"), !!ResolveDefinition(A::BuyBrick, DefaultId(A::BuyMetal), Catalog));
    TestFalse(TEXT("类型不符合时拒绝"), !!ResolveDefinition(A::Trade, DefaultId(A::Start), Catalog));
    TestFalse(TEXT("通用交易必须有条目"), !!ResolveDefinition(A::Trade, 0, Catalog));
    auto Bag = Stock;
    int32 Products = 0, Duration = 0;
    TestTrue(TEXT("木板开工后扣料，记录产量和时长"), Recipe(Catalog.Find(DefaultId(A::Start)), Bag, Products, Duration, World) ==
        EGHResult::Success && Products == 1 && Duration == 3000 && Bag.Quantity(Wood) == 2 && Bag.Quantity(Plank) == 1);
    TestTrue(TEXT("背包按原配方生成实例"), Recipe(Catalog.Find(DefaultId(A::Craft)), Bag, Products, Duration, World) ==
        EGHResult::Success && Duration == 0 && Bag.Layout.Has(GH::Pack::EEntry::SurveyPack) && Bag.Quantity(Plank) == 0 &&
        Bag.Quantity(Metal) == 1);
    const auto Before = Bag;
    int64 Balance = 0;
    TestTrue(TEXT("余额不足不扣款"), Exchange(Catalog.Find(DefaultId(A::BuyMetal)), Bag, Balance, World) == EGHResult::Funds && !Balance);
    Balance = MAX_int64;
    TestTrue(TEXT("卖出溢出不扣料"), Exchange(Catalog.Find(DefaultId(A::SellWood)), Bag, Balance, World) == EGHResult::Funds && Balance == MAX_int64);
    TestTrue(TEXT("重复制作拒绝"), Recipe(Catalog.Find(DefaultId(A::Craft)), Bag, Products, Duration, World) == EGHResult::Already);
    TestTrue(TEXT("拒绝后库存和布局保持不变"), Bag.Revision == Before.Revision && Bag.Layout.Version == Before.Layout.Version &&
        Bag.Bag == Before.Bag && Bag.Layout.NextInstance == Before.Layout.NextInstance);

    Rows.Add(TEXT("2097|20|On|Work|8091|烧制砖块|Brick|2|2000|Wood=1,Metal=2"));
    Rows.Add(TEXT("8091|20|Off|Facility|Foundation|砖坊|Mill|1|-|Wood=2,Metal=1"));
    TestTrue(TEXT("启用的工单不可引用停用设施"), BuildCatalog(Rows, Catalog).Contains(TEXT("Station")) &&
        Catalog.Version == Version);
    Rows.Last().ReplaceInline(TEXT("|Off|"), TEXT("|On|"));
    Rows.Add(TEXT("2098|21|On|Work|Mill|处理木料|Wood|3|1000|Wood=2"));
    TestTrue(TEXT("工单可前向引用新设施"), BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Version != Version);
    TestFalse(TEXT("设施请求不可冒用工单编号"), !!ResolveDefinition(A::BuildMill, 2097, Catalog));
    TestFalse(TEXT("设施请求不可省略编号"), !!ResolveDefinition(A::BuildMill, 0, Catalog));
    Bag = Stock;
    TestTrue(TEXT("默认锯木厂费用与调参一致"), Recipe(ResolveDefinition(A::BuildMill, 8001, Catalog), Bag,
        Products, Duration, World) == EGHResult::Success && !Bag.Quantity(Wood) && Bag.Quantity(Metal) == 2);
    Bag = Stock;
    TestTrue(TEXT("设施材料合并扣费"), Recipe(ResolveDefinition(A::BuildMill, 8091, Catalog), Bag, Products, Duration,
        World) == EGHResult::Success && Bag.Quantity(Wood) == 2 && Bag.Quantity(Metal) == 1 && Bag.Revision == 2);
    FGHJournal Order;
    const auto* Work = Catalog.Find(2097);
    TestTrue(TEXT("营地和其他设施不能办理专用工单"), StartOrder(Work, 0, Bag, Order, World) == EGHResult::Invalid &&
        StartOrder(Work, 8001, Bag, Order, World) == EGHResult::Invalid);
    TestTrue(TEXT("缺一项原料不扣费、不建单"), StartOrder(Work, 8091, Bag, Order, World) == EGHResult::Missing &&
        Bag.Quantity(Wood) == 2 && Bag.Revision == 2 && Order.OrderInputs.IsEmpty());
    Bag = Stock;
    TestTrue(TEXT("多材料扣费与产物同时封存"), StartOrder(Work, 8091, Bag, Order, World) == EGHResult::Success &&
        Bag.Quantity(Wood) == 3 && Bag.Quantity(Metal) == 0 && Bag.Quantity(Brick) == 0 &&
        Order.Consumed(Wood) == 1 && Order.Consumed(Metal) == 2 && Order.Produced(Brick) == 2 &&
        Order.OrderFacilityId == 8091 && Order.OrderDefinitionId == 2097 && Order.OrderDurationMs == 2000);
    Order.Order = EGHOrder::Running;
    TestTrue(TEXT("加工期间同时保护原料和成品容量"), !OrderFits(Order, Metal, 1) &&
        !OrderFits(Order, Brick, 1) && OrderFits(Order, Brick, 2));
    Order.Order = EGHOrder::Refund;
    Bag.MaterialLimit = 1;
    TestTrue(TEXT("退款容量不足时一项也不入包"), OrderFits(Order, Brick, 1) && !OrderFits(Order, Metal, 1) &&
        CollectOrder(Order, Bag) == EGHResult::NoRoom && Bag.Quantity(Wood) == 3 && !Bag.Quantity(Metal) && Bag.Revision == 2);
    Bag.MaterialLimit = 2;
    auto Returned = Bag;
    TestTrue(TEXT("恢复容量后整单退款"), CollectOrder(Order, Returned) == EGHResult::Success && Returned.Bag == Stock.Bag);
    Order.Order = EGHOrder::Ready;
    TestTrue(TEXT("完工时只保护成品并按快照入包"), OrderFits(Order, Metal, 1) && !OrderFits(Order, Brick, 1) &&
        CollectOrder(Order, Bag) == EGHResult::Success && Bag.Quantity(Brick) == 2 && Bag.Quantity(Metal) == 0);
    Bag = Stock;
    Bag.WoodLimit = 4;
    TestTrue(TEXT("同料加工按扣费后容量检查，超限不扣费"), StartOrder(Catalog.Find(2098), 0, Bag, Order, World)
        == EGHResult::NoRoom && Bag.Bag == Stock.Bag && Order.OrderDefinitionId == 2097);
    Bag.WoodLimit = 5;
    TestTrue(TEXT("同料加工先扣全量投入，不提前净额结算"), StartOrder(Catalog.Find(2098), 0, Bag, Order, World)
        == EGHResult::Success && Bag.Quantity(Wood) == 2 && Order.Consumed(Wood) == 2 && Order.Produced(Wood) == 3 &&
        !Order.Consumed(Metal) && !Order.Produced(Brick));
    Order.Order = EGHOrder::Ready;
    TestTrue(TEXT("同料加工领取全部产量"), CollectOrder(Order, Bag) == EGHResult::Success && Bag.Quantity(Wood) == 5);
    World->DestroyWorld(false);
    return true;
}
#endif
