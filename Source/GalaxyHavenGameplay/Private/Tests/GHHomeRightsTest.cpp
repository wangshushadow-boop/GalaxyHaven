#include "Home/GHHomeRules.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Planet/GHPlanetCatalog.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeRightsTest, "GalaxyHaven.Server.HomeRights",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHHomeRightsTest::RunTest(const FString&)
{
    using namespace GH::Home;
    using A = EGHHomeAction;
    using R = EGHHomeRight;
    const FString Owner = TEXT("pilot"), Friend = TEXT("visitor");
    const auto* Site = GetDefault<UGHPlanetCatalog>()->Find(TEXT("H2"));
    if (!TestTrue(TEXT("正式家园定义"), Site && Site->Role == EGHPlanetRole::Home)) return false;
    const FOffer Quote{200, 1000, 7};
    FDeed Deed;
    Deed.Id = Site->Id;
    int64 Balance = 199;
    const auto Act = [&](A Action, int64 Time = 10)
    {
        return Plan(Deed, Balance, Quote, Owner, Friend, Action, Site->Templates[0], *Site, Time);
    };
    TestFalse(TEXT("余额不足拒绝租赁"), Act(A::Rent));
    Balance = 1400;
    TestFalse(TEXT("拒绝非法地貌"), Plan(Deed, Balance, Quote, Owner, Friend, A::Buy, TEXT("Bad"), *Site, 10));
    TestTrue(TEXT("扣款与租约对应"), Act(A::Rent) && Balance == 1200 && Deed.Until == 604810 && Deed.Revision == 1);
    TestFalse(TEXT("拒绝再次承租"), Act(A::Rent));
    TestFalse(TEXT("其他角色不能买断"), Plan(Deed, Balance, Quote, Friend, Owner, A::Buy, {}, *Site, 10));
    TestTrue(TEXT("访客仅能进入"), Act(A::Invite) && Deed.Allows(Friend, R::Visit, 11) &&
        !Deed.Allows(Friend, R::Build, 11) && !Deed.Allows(Friend, R::Dismantle, 11) &&
        !Deed.Allows(Friend, R::Manage, 11));
    TestTrue(TEXT("协作者不能取物"), Act(A::Collaborate) && Deed.Allows(Friend, R::Build, 11) &&
        Deed.Allows(Friend, R::Dismantle, 11) && !Deed.Allows(Friend, R::Manage, 11));
    TestTrue(TEXT("撤销权限立即阻止抵达"), Act(A::Revoke) && !Deed.Allows(Friend, R::Visit, 11));
    TestTrue(TEXT("续租按原到期时间顺延"), Act(A::Renew, 500) && Balance == 1000 && Deed.Until == 1209610);
    const auto Lease = Deed;
    TestTrue(TEXT("买断永久有效且不可退租"), Act(A::Buy) && !Balance && !Act(A::Release) &&
        Deed.Allows(Owner, R::Manage, MAX_int64) && !Act(A::Recover));
    Deed = Lease;
    Balance = 1000;
    TestTrue(TEXT("到期封存，回收后才能出租"), !Deed.Allows(Owner, R::Manage, 1209610) &&
        !Act(A::Renew, 1209610) && !Act(A::Rent, 1209610) && Act(A::Recover, 1209610) &&
        Deed.Owner.IsEmpty() && !Act(A::Recover, 1209610) && Act(A::Buy, 1209611) && !Balance);
    Deed = Lease;
    TestTrue(TEXT("退租终止使用，不重复结算"), Act(A::Release, 31) && !Act(A::Release, 31) &&
        !Deed.Allows(Owner, R::Visit, 31) && Act(A::Recover, 31) && !Balance);
    return true;
}
#endif
