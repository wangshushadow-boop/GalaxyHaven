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
    FRegistry Registry;
    Registry.Names = {Owner, Friend};
    Registry.Sites.Add(Deed);
    auto& Expired = Registry.Sites[0];
    Expired.Until = 1;
    TestTrue(TEXT("定时器封存前已拒绝准入，查询不改动产权"),
        !Registry.CanEnter(0, Deed.Id) && !Registry.CanEnter(1, Deed.Id) &&
        !Expired.bSealed && !Expired.bSealPending && Expired.Revision == Deed.Revision);
    TestFalse(TEXT("专服时间不可用时拒绝经营"), Deed.Allows(Owner, R::Manage, 0));
    TestTrue(TEXT("撤销权限立即阻止抵达"), Act(A::Revoke) && !Deed.Allows(Friend, R::Visit, 11));
    TestTrue(TEXT("续租按原到期时间顺延"), Act(A::Renew, 500) && Balance == 1000 && Deed.Until == 1209610);
    const auto Lease = Deed;
    TestTrue(TEXT("买断永久有效且不可退租"), Act(A::Buy) && !Balance && !Act(A::Release) &&
        Deed.Allows(Owner, R::Manage, MAX_int64) && !Act(A::Recover));
    for (const bool bRelease : {false, true})
    {
        Deed = Lease;
        Balance = 1000;
        if (!TestTrue(TEXT("封存前允许协作"), Act(A::Collaborate))) return false;
        const int64 Revision = Deed.Revision;
        const int64 Cutoff = bRelease ? 300 : Deed.Until;
        if (bRelease)
            TestTrue(TEXT("退租立即封存"), Act(A::Release, Cutoff));
        else
        {
            TestTrue(TEXT("到期立即拒绝操作，封存落库前不能回收"),
                !Deed.Allows(Owner, R::Manage, Cutoff) && !Act(A::Renew, Cutoff) && !Act(A::Recover, Cutoff));
            Deed.Seal();
        }
        const int64 Earlier = Cutoff - 1;
        TestTrue(TEXT("封存只推进一次版本，保留主人与结算截止时间，撤销访客权限"),
            Deed.bSealed && Deed.Until == Cutoff && Deed.Revision == Revision + 1 &&
            Deed.Owner == Owner && Deed.Guest.IsEmpty() && Deed.Access == EGHHomeAccess::None);
        TestTrue(TEXT("回拨不能恢复访问、管理、建造或修改租约"),
            !Deed.Allows(Owner, R::Visit, Earlier) && !Deed.Allows(Owner, R::Manage, Earlier) &&
            !Deed.Allows(Friend, R::Build, Earlier) && !Act(A::Renew, Earlier) && !Act(A::Buy, Earlier) &&
            !Act(A::Release, Earlier) && !Act(A::Invite, Earlier) && !Act(A::Rent, Earlier) && Balance == 1000);
        TestTrue(TEXT("仅主人能在回拨期间回收一次，回收后允许重新签约"),
            !Plan(Deed, Balance, Quote, Friend, Owner, A::Recover, {}, *Site, Earlier) &&
            Act(A::Recover, Earlier) && !Act(A::Recover, Earlier) && !Deed.bSealed && Deed.Owner.IsEmpty() &&
            Act(A::Rent, Earlier) && Balance == 800 && Deed.Allows(Owner, R::Manage, Earlier) &&
            !Deed.Allows(Friend, R::Visit, Earlier));
    }
    Deed.bFrozen = true;
    TestTrue(TEXT("租期不可核实时拒绝进入、续租、买断和授权，允许主人主动退租"),
        !Deed.Allows(Owner, R::Visit, 30) && !Act(A::Renew, 30) && !Act(A::Buy, 30) &&
        !Act(A::Invite, 30) && Act(A::Release, 30) && !Deed.bFrozen && Deed.bSealed);
    return true;
}
#endif
