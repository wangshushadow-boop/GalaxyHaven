#include "Galaxy/GHGalaxyHost.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHMonsterDefinition.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetTravelTest, "GalaxyHaven.Server.PlanetTravel",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetTravelTest::RunTest(const FString&)
{
    using ELogin = FGHPlayerSlot::ELogin;
    const FString Hub = TEXT("C"), Hill = TEXT("B1");
    FGHPlayerSlot Traveler;
    TestTrue(TEXT("首次只能登录入口星球"),
        Traveler.Admit(Hill, Hub, {}, 0.).Result == ELogin::Refused && Traveler.Admit(Hub, Hub, {}, 0.).Result == ELogin::Prepare);
    auto& Snapshot = Traveler.Offline.Emplace();
    Traveler.Arrive(Hub, Snapshot);
    Snapshot.Session.Journal.Wallet.Balance = 7;
    const FGuid Outbound = FGuid::NewGuid();
    Traveler.Flight = {Outbound, Hill, 60.};
    TestTrue(TEXT("目的地、航班号和 60 秒期限均须匹配"),
        Traveler.Admit(Hub, Hub, Outbound, 1.).Result == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, FGuid::NewGuid(), 2.).Result == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, {}, 3.).Result == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, Outbound, 60.).Result == ELogin::Refused);
    TestTrue(TEXT("来源重登撤销未提交航班"),
        Traveler.Admit(Hub, Hub, {}, 61.).Result == ELogin::Prepare && !Traveler.Flight.Id.IsValid());

    const FGuid Retry = FGuid::NewGuid();
    Traveler.Flight = {Retry, Hill, 121., FGHFlightPlan{}};
    const auto Stale = Traveler.Admit(Hill, Hub, Outbound, 62.);
    const auto Accepted = Traveler.Admit(Hill, Hub, Retry, 63.);
    TestTrue(TEXT("旧请求不能占用同一目的地的新航班，准备期间原星快照不变"),
        Stale.Result == ELogin::Refused && !Stale.Plan && Accepted.Result == ELogin::Prepare &&
        Accepted.Plan && Accepted.Deadline == 121. && !Traveler.Flight.Plan &&
        Traveler.Current == Hub && Traveler.Offline && Traveler.Offline->Session.Journal.Wallet.Balance == 7 &&
        Traveler.Admit(Hill, Hub, Retry, 64.).Result == ELogin::Refused);
    Traveler.Online = GetMutableDefault<AGHInventoryPlayerController>();
    TestTrue(TEXT("落地准备期间不可重复登录"), Traveler.Admit(Hub, Hub, {}, 65.).Result == ELogin::Refused);
    Traveler.Online.Reset();
    TestTrue(TEXT("准备失败重登仍归原星"), Traveler.Admit(Hub, Hub, {}, 66.).Result == ELogin::Prepare &&
        Traveler.Current == Hub && Traveler.Offline && Traveler.Offline->Session.Journal.Wallet.Balance == 7);

    Traveler.Arrive(Hill, Snapshot);
    const FGuid Inbound = FGuid::NewGuid();
    Traveler.Flight = {Inbound, Hub, 130.};
    TestTrue(TEXT("返航提交前在期限内普通登录入口，仍重定向至资源星并撤销航班"),
        Traveler.Admit(Hub, Hub, {}, 71.).Result == ELogin::Redirect &&
        Traveler.Admit(Hub, Hub, Inbound, 72.).Result == ELogin::Refused &&
        Traveler.Current == Hill && Traveler.Admit(Hill, Hub, {}, 73.).Result == ELogin::Prepare);
    const FGuid Return = FGuid::NewGuid();
    Traveler.Flight = {Return, Hub, 140.};
    TestTrue(TEXT("有效返航只授权一次，落地前不提前改写归属"),
        Traveler.Admit(Hub, Hub, Return, 81.).Result == ELogin::Prepare && Traveler.Current == Hill &&
        Traveler.Admit(Hub, Hub, Return, 82.).Result == ELogin::Refused);
    Traveler.Arrive(Hub, Snapshot);
    TestTrue(TEXT("提交后重登留在目标星，不能重放航班或直达其他星"),
        Traveler.Current == Hub && Snapshot.Session.Journal.Wallet.Balance == 7 &&
        Traveler.Admit(Hub, Hub, {}, 83.).Result == ELogin::Prepare &&
        Traveler.Admit(Hub, Hub, Return, 84.).Result == ELogin::Refused &&
        Traveler.Admit(TEXT("H1"), Hub, {}, 85.).Result == ELogin::Refused);

    const FString Home = TEXT("H2");
    FGHGalaxyHost Host;
    Host.Entry = Hub;
    Host.Homes.Names = {TEXT("guest"), TEXT("pilot")};
    auto& Deed = Host.Homes.Sites.AddDefaulted_GetRef();
    Deed.Id = Home;
    Deed.Owner = TEXT("pilot");
    Deed.Guest = TEXT("guest");
    Deed.Access = EGHHomeAccess::Visitor;
    Deed.Revision = 3;
    Deed.Gate = Hub;
    FGHJournal Log;
    FGHFlightPlan Plan;
    FGHInventorySnapshot TravelBag;
    TravelBag.Layout.Initialize({});
    TravelBag.Stock.Init(0, GH::Stock::SlotCount);
    TravelBag.Fractions.Init(0, GH::Inventory::MaterialCount());
    TravelBag.Chest.Init(100, GH::Inventory::MaterialCount());
    TestTrue(TEXT("没有船和余额也能往返主星"), Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Valid());
    GH::Inventory::FAmounts Carried{};
    Carried[GH::Inventory::Wood] = 64;
    TravelBag.Layout.Initialize(Carried);
    TestFalse(TEXT("登船后改变载荷使旧报价失效"), Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Valid());
    Plan.Quantity = 64;
    TestTrue(TEXT("空舱背包仍按八批计算，留在原星的箱子不计入"),
        Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Seconds == 48);
    const auto ViaHub = GH::Transit::Quote(EGHRoute::Shuttle, Hill, Home, Plan.Quantity);
    Plan.ToRevision = Deed.Revision;
    TestTrue(TEXT("中转两程均计时，不能凭中转报价搭直达班船"), ViaHub.bViaHub && ViaHub.Seconds == 96 &&
        !Host.CheckFlight(0, Hill, Home, Plan, TravelBag, Log).Valid());
    Plan.ToRevision = 0;
    TravelBag.Stock[0] = 1;
    Plan.Quantity = 65;
    TestTrue(TEXT("背包和随身仓合并超载仍可免费回主星"),
        Host.CheckFlight(0, Hill, Hub, Plan, TravelBag, Log).Seconds == 54);
    TravelBag.Stock[0] = 0;
    Plan.Quantity = 64;
    Plan.Route = EGHRoute::Freight;
    TestFalse(TEXT("物流不能代替角色准入"), Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Valid());
    Plan.Route = EGHRoute::Ship;
    TestFalse(TEXT("无船不能驾驶"), Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Valid());
    auto& Ship = Log.Ship;
    Ship.bOwned = true;
    Ship.Fuel = 10;
    TestTrue(TEXT("背包与货舱同价"), Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Fuel == 10);
    Plan.Route = EGHRoute::Gate;
    Plan.ToRevision = Deed.Revision;
    Log.Wallet.Balance = 2;
    TestFalse(TEXT("货物卸入背包不能绕开虫洞限载"), Host.CheckFlight(0, Hub, Home, Plan, TravelBag, Log).Valid());
    Log.Wallet.Balance = 0;
    Plan.ToRevision = 0;
    Plan.Route = EGHRoute::Ship;
    TravelBag.Layout.Initialize({});
    Ship.Quantity = Plan.Quantity = 16;
    Ship.Material = Plan.Material = GH::Inventory::Wood;
    Ship.Fuel = 7;
    TestFalse(TEXT("燃料不足不能直飞两段航程"), Host.CheckFlight(0, TEXT("A1"), Hill, Plan, TravelBag, Log).Valid());
    Ship.Fuel = 8;
    TestTrue(TEXT("报价不提前扣油或移动货物"), Host.CheckFlight(0, TEXT("A1"), Hill, Plan, TravelBag, Log).Fuel == 8 &&
        Ship.Fuel == 8 && Ship.Quantity == 16);
    auto Candidate = Log;
    Host.CheckFlight(0, TEXT("A1"), Hill, Plan, TravelBag, Log).Apply(Candidate);
    TestTrue(TEXT("落地只结算候选日志，原星不扣油"), Candidate.Ship.Fuel == 0 && Ship.Fuel == 8 &&
        Candidate.Revision == Log.Revision + 1 && Candidate.Wallet.Balance == Log.Wallet.Balance);
    Plan.Quantity = 1;
    TestFalse(TEXT("少报载量不能减少燃料消耗"), Host.CheckFlight(0, Hub, Hill, Plan, TravelBag, Log).Valid());
    Plan.Quantity = Ship.Quantity;
    Plan.Route = EGHRoute::Gate;
    Plan.ToRevision = 3;
    TestFalse(TEXT("维护费不足"), Host.CheckFlight(0, Hub, Home, Plan, TravelBag, Log).Valid());
    Log.Wallet.Balance = 2;
    TestTrue(TEXT("访客可走固定两端，不能改目的地"), Host.CheckFlight(0, Hub, Home, Plan, TravelBag, Log).Coins == 2 &&
        !Host.CheckFlight(0, Hill, Home, Plan, TravelBag, Log).Valid());
    TravelBag.Fractions[0] = 1;
    auto& Freight = Log.Quest.Entries.AddDefaulted_GetRef();
    Freight.Kind = EGHQuestKind::Freight;
    Freight.Stage = EGHQuest::Ready;
    Freight.Target = 3;
    TestEqual(TEXT("散料合并向上取整，未交付的委托随货计量"), GH::Transit::Payload(TravelBag, Log), 20);
    Freight.Stage = EGHQuest::Claimed;
    TravelBag.Fractions[0] = 0;
    TestEqual(TEXT("已交付的委托不计入载荷"), GH::Transit::Payload(TravelBag, Log), 16);
    Host.SetHomeIsolation(Home, true);
    TestFalse(TEXT("目的地关闭拒绝落地"), Host.CheckFlight(0, Hub, Home, Plan, TravelBag, Log).Valid());
    Swap(Plan.FromRevision, Plan.ToRevision);
    TestFalse(TEXT("出发地隔离拒绝登船"), Host.CheckFlight(0, Home, Hub, Plan, TravelBag, Log).Valid());
    Host.SetHomeIsolation(Home, false);
    TestTrue(TEXT("解除隔离后仍可使用同一扇门"), Host.CheckFlight(0, Home, Hub, Plan, TravelBag, Log).Valid());
    Deed.Guest.Reset();
    TestFalse(TEXT("来源撤权立即拒绝"), Host.CheckFlight(0, Home, Hub, Plan, TravelBag, Log).Valid());
    Deed.Guest = TEXT("guest");
    ++Deed.Revision;
    TestFalse(TEXT("重授访问权不复活旧票"), Host.CheckFlight(0, Home, Hub, Plan, TravelBag, Log).Valid());
    Deed.Seal();
    TestTrue(TEXT("封存拆除虫洞并保留角色货舱"), Deed.Gate.IsEmpty() && Ship.Quantity == 16 && Log.Wallet.Balance == 2);
    auto& Guest = Host.Players.Add(0);
    auto& Pending = Guest.Offline.Emplace();
    Pending.Inventory.Snapshot.Chest.Init(0, GH::Inventory::MaterialCount());
    Guest.Current = Hub;
    Guest.Flight = {Outbound, Home, FPlatformTime::Seconds() + 60.};
    TestFalse(TEXT("尚未验票的入站航班阻止回收"), Host.Vacant(Home));
    Guest.Flight.Deadline = 0.;
    TestTrue(TEXT("超时航班不再占用星位"), Host.Vacant(Home));
    Guest.Arrive(Home, Pending);
    Guest.Flight = {Return, Hub, FPlatformTime::Seconds() + 60.};
    TestFalse(TEXT("返航途中不能提前把归属改为主星"), Host.Vacant(Home));
    TestTrue(TEXT("验票时仍从家园出发"),
        Guest.Admit(Hub, Hub, Return, FPlatformTime::Seconds()).Result == ELogin::Prepare && Guest.Current == Home);
    Guest.Online = GetMutableDefault<AGHInventoryPlayerController>();
    TestFalse(TEXT("验票到完成落地期间不能回收"), Host.Vacant(Home));
    Guest.Arrive(Hub, Pending);
    TestTrue(TEXT("抵达后可回收"), Host.Vacant(Home));
    Guest.Online.Reset();

    Guest.Arrive(Home, Pending);
    Pending.Inventory.Snapshot.Chest[0] = 7;
    Pending.Session.Journal.Wallet.Balance = 9;
    Host.SetHomeIsolation(Home, true);
    TestTrue(TEXT("隔离中不能开星或回收"), !Host.Open(Home) && !Host.Vacant(Home));
    Host.Retire(Home);
    TestTrue(TEXT("失效世界也能解除隔离，不丢离线资产"),
        Host.Vacant(Home) && Guest.Current == Home && Pending.Inventory.Snapshot.Chest[0] == 7);
    Guest.Arrive(Hub, Pending);
    TestTrue(TEXT("家园故障回主星保留随身资产，箱子留在原星"),
        Pending.Session.Journal.Wallet.Balance == 9 && !Pending.Inventory.Snapshot.Chest[0] &&
        Guest.Holds.FindChecked(Home).Inventory.Chest[0] == 7);

    const FString Entry = TEXT("H1"), Forest = TEXT("A1"), Valley = TEXT("A2");
    FGHPlayerSlot Slot;
    FGHOfflinePlayer Data;
    auto& Bag = Data.Inventory.Snapshot;
    auto& Journal = Data.Session.Journal;
    auto& Work = Journal.Production;
    auto& Queue = Data.Session.Rewards;
    constexpr auto Site = EGHMonsterSite::Field;
    Slot.Arrive(Entry, Data);
    Bag.Revision = 3;
    Bag.Chest.Init(0, GH::Inventory::MaterialCount());
    Bag.Chest[0] = 12;
    Data.Inventory.Ammo.Reserve = 51;
    Journal.Wallet.Balance = 97;
    Journal.Revision = 7;
    auto& Mill = Work.Places.AddDefaulted_GetRef();
    Mill.Id = 5;
    Mill.Order.Id = 6;
    Mill.Order.Stage = EGHOrder::Running;
    Data.Session.Production.Add(5).Remaining = 1.25f;
    Queue.Grant(Site, 4, FGHRewardDrop{1, 1, 1, 0, 2}, Journal.Loot);

    Slot.Arrive(Forest, Data);
    TestTrue(TEXT("随身库存及掉落跟随玩家，异地工单仅保留交付预算"),
        Bag.Revision == 3 && Data.Inventory.Ammo.Reserve == 51 && Journal.Wallet.Balance == 97 &&
        Bag.Quantity(0, false) == 0 && !Work.Find(5) && Data.Session.Production.IsEmpty() &&
        Work.Away.Num() == 1 && Work.Away[0].Id == 6 && Work.AwayFacilities == 1 &&
        Queue.CanGrant(Site, 4, true, Journal.Loot) && Journal.Loot.Pending == 1);
    Bag.Chest[0] = 2;
    Work.Places[0].Order.Stage = EGHOrder::Ready;
    Queue.Grant(Site, 4, {}, Journal.Loot);
    Slot.Arrive(Valley, Data);
    TestTrue(TEXT("异地预留可跨多颗星累加"), Work.Away.Num() == 2 && Bag.Quantity(0, false) == 0);
    Slot.Arrive(Entry, Data);
    const auto* Back = Work.Find(5);
    TestTrue(TEXT("回到家园只恢复本星箱子、计时与击败流水"),
        Back && Back->Order.Id == 6 && Data.Session.Production.FindRef(5).Remaining == 1.25f &&
        Work.Away.Num() == 1 && !Work.AwayFacilities && Bag.Quantity(0, false) == 12 &&
        !Queue.CanGrant(Site, 4, false, Journal.Loot) && Queue.CanCollect(Journal.Loot));
    Slot.Arrive(Forest, Data);
    Slot.Arrive(Forest, Data);
    TestTrue(TEXT("同星重连不会重复交付或重复占用预留"),
        Bag.Quantity(0, false) == 2 && Work.Places[0].Order.Stage == EGHOrder::Ready &&
        Work.Away.Num() == 1 && Work.AwayFacilities == 1 && Slot.Holds.Num() == 2 &&
        !Slot.Holds.Contains(Forest) && !Slot.Flight.Id.IsValid());
    return true;
}
#endif
