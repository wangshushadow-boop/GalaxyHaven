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
        Traveler.Admit(Hill, Hub, {}, 0.) == ELogin::Refused && Traveler.Admit(Hub, Hub, {}, 0.) == ELogin::Prepare);
    auto& Snapshot = Traveler.Offline.Emplace();
    Traveler.Arrive(Hub, Snapshot);
    Snapshot.Session.Journal.Wallet.Balance = 7;
    const FGuid Outbound = FGuid::NewGuid();
    Traveler.Flight = {Outbound, Hill, 60.};
    TestTrue(TEXT("目的地、航班号和 60 秒期限均须匹配"),
        Traveler.Admit(Hub, Hub, Outbound, 1.) == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, FGuid::NewGuid(), 2.) == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, {}, 3.) == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, Outbound, 60.) == ELogin::Refused);
    TestTrue(TEXT("来源重登撤销未提交航班"),
        Traveler.Admit(Hub, Hub, {}, 61.) == ELogin::Prepare && !Traveler.Flight.Id.IsValid());

    const FGuid Retry = FGuid::NewGuid();
    Traveler.Flight = {Retry, Hill, 121.};
    TestTrue(TEXT("旧请求不能占用同一目的地的新航班，准备期间原星快照不变"),
        Traveler.Admit(Hill, Hub, Outbound, 62.) == ELogin::Refused &&
        Traveler.Admit(Hill, Hub, Retry, 63.) == ELogin::Prepare &&
        Traveler.Current == Hub && Traveler.Offline && Traveler.Offline->Session.Journal.Wallet.Balance == 7 &&
        Traveler.Admit(Hill, Hub, Retry, 64.) == ELogin::Refused);
    Traveler.Online = GetMutableDefault<AGHInventoryPlayerController>();
    TestTrue(TEXT("落地准备期间不可重复登录"), Traveler.Admit(Hub, Hub, {}, 65.) == ELogin::Refused);
    Traveler.Online.Reset();
    TestTrue(TEXT("准备失败重登仍归原星"), Traveler.Admit(Hub, Hub, {}, 66.) == ELogin::Prepare &&
        Traveler.Current == Hub && Traveler.Offline && Traveler.Offline->Session.Journal.Wallet.Balance == 7);

    Traveler.Arrive(Hill, Snapshot);
    const FGuid Inbound = FGuid::NewGuid();
    Traveler.Flight = {Inbound, Hub, 130.};
    TestTrue(TEXT("返航提交前在期限内普通登录入口，仍重定向至资源星并撤销航班"),
        Traveler.Admit(Hub, Hub, {}, 71.) == ELogin::Redirect &&
        Traveler.Admit(Hub, Hub, Inbound, 72.) == ELogin::Refused &&
        Traveler.Current == Hill && Traveler.Admit(Hill, Hub, {}, 73.) == ELogin::Prepare);
    const FGuid Return = FGuid::NewGuid();
    Traveler.Flight = {Return, Hub, 140.};
    TestTrue(TEXT("有效返航只授权一次，落地前不提前改写归属"),
        Traveler.Admit(Hub, Hub, Return, 81.) == ELogin::Prepare && Traveler.Current == Hill &&
        Traveler.Admit(Hub, Hub, Return, 82.) == ELogin::Refused);
    Traveler.Arrive(Hub, Snapshot);
    TestTrue(TEXT("提交后重登留在目标星，不能重放航班或直达其他星"),
        Traveler.Current == Hub && Snapshot.Session.Journal.Wallet.Balance == 7 &&
        Traveler.Admit(Hub, Hub, {}, 83.) == ELogin::Prepare &&
        Traveler.Admit(Hub, Hub, Return, 84.) == ELogin::Refused &&
        Traveler.Admit(TEXT("H1"), Hub, {}, 85.) == ELogin::Refused);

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
    Queue.Grant(Site, 4, FGHRewardQueue::FDrop{1, 1, 1, 0, 2}, Journal.Loot);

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
