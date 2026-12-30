#include "Galaxy/GHGalaxyHost.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHMonsterDefinition.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetTravelTest, "GalaxyHaven.Server.PlanetTravel",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetTravelTest::RunTest(const FString&)
{
    // 交接中断按最后一次 Arrive 恢复，过期票据与重复请求都不能改变归属。
    const FString Hub = TEXT("C"), Hill = TEXT("B1");
    FGHPlayerSlot Flight;
    FGHOfflinePlayer Snapshot;
    Flight.Arrive(Hub, Snapshot);
    Flight.Destination = Hill;
    Flight.Deadline = 60.;
    TestTrue(TEXT("提交前掉线仍可回主星，过期不能登上目标星"),
        Flight.Current == Hub && Flight.Admits(Hub, Hub, 59.) && !Flight.Admits(Hill, Hub, 60.));
    Flight.Arrive(Hub, Snapshot);
    TestFalse(TEXT("来源重连后取消旧许可"), Flight.Admits(Hill, Hub, 59.));
    Flight.Arrive(Hill, Snapshot);
    TestTrue(TEXT("提交后落地中断保留目标星，入口仅用于重连重定向"),
        Flight.Current == Hill && Flight.Admits(Hill, Hub, 61.) && Flight.Admits(Hub, Hub, 61.) &&
        !Flight.Admits(TEXT("H1"), Hub, 61.) && !Flight.Admits(TEXT("A1"), Hub, 61.));

    const FString Entry = TEXT("H1"), Forest = TEXT("A1"), Valley = TEXT("A2");
    FGHPlayerSlot Slot;
    FGHOfflinePlayer Data;
    auto& Bag = Data.Inventory.Snapshot;
    auto& Journal = Data.Session.Journal;
    auto& Work = Journal.Production;
    auto& Queue = Data.Session.Rewards;
    constexpr auto Site = EGHMonsterSite::Field;
    TestTrue(TEXT("首次只能登录入口星球"), Slot.Admits(Entry, Entry, 0.) && !Slot.Admits(Forest, Entry, 0.));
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
    Queue.Grant(Site, 4, FGHRewardQueue::FDrop{1, 1, 1, 0, 2}, Journal.Loot);

    Slot.Destination = Forest;
    Slot.Deadline = 5.;
    TestTrue(TEXT("授权限定目的地与有效期"), Slot.Admits(Forest, Entry, 4.) && !Slot.Admits(Valley, Entry, 4.) &&
        !Slot.Admits(Forest, Entry, 5.));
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
        !Slot.Holds.Contains(Forest) && Slot.Destination.IsEmpty() && !Slot.Deadline);
    return true;
}
#endif
