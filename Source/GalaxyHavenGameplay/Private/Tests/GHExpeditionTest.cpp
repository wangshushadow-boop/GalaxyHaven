#include "Coop/GHExpedition.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHExpeditionTest, "GalaxyHaven.Server.Expedition",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHExpeditionTest::RunTest(const FString&)
{
    using namespace GH::Coop;
    using A = EExpedition;
    FContext Leader, Partner;
    Leader.Me = Partner.Peer = TEXT("alpha");
    Partner.Me = Leader.Peer = TEXT("beta");
    Leader.bHub = Partner.bHub = true;
    Leader.Now = Partner.Now = 100;
    FGHExpedition S;
    int64 Paid = 0;
    const auto Do = [&](FContext C, A Action, int32 Lamp = 0, int64 Id = 0)
    {
        C.Action = uint8(Action);
        C.Quantity = Lamp;
        C.EventId = Id;
        FEffect Effect;
        const bool bOk = ApplyExpedition(S, C, Effect).IsEmpty();
        Paid += Effect.Coins;
        TestTrue(TEXT("每次转移后均可读档"), S.Valid());
        return bOk;
    };
    auto Other = Partner;
    Other.Me = TEXT("outsider");
    if (!TestTrue(TEXT("邀请只归指定同伴，重复邀请、代接和越权解散无效"),
        Do(Leader, A::Invite) && !Do(Partner, A::Invite) && !Do(Other, A::Accept) &&
        !Do(Leader, A::Accept) && !Do(Other, A::Leave) && Do(Partner, A::Accept) && !Do(Partner, A::Accept))) return false;
    auto Hidden = S;
    FilterExpedition(Hidden, Other.Me);
    TestTrue(TEXT("非成员只能看到占用时间"), Hidden.EventId == 0 && Hidden.Captain.IsEmpty() &&
        Hidden.Partner.IsEmpty() && Hidden.Deadline == S.Deadline);
    Leader.bHub = Partner.bHub = false;
    Leader.bResource = Partner.bResource = true;
    Leader.Planet = TEXT("A1");
    Partner.Planet = TEXT("B1");
    const int64 First = S.EventId;
    if (!TestTrue(TEXT("只有队长能定位，异星、旧事件和同人重复击败不能推进"),
        !Do(Partner, A::Locate) && Do(Leader, A::Locate) && !Do(Leader, A::Locate) &&
        !ActiveExpedition(S, Partner) && !Do(Partner, A::Defeat, 0, First) &&
        !Do(Leader, A::Defeat, 0, First + 1) && ActiveExpedition(S, Leader) == First &&
        Do(Leader, A::Defeat, 0, First) && !Do(Leader, A::Defeat, 0, First) && S.Credit == 1)) return false;
    Partner.Planet = Leader.Planet;
    if (!TestTrue(TEXT("双方有效贡献后才能交替解谜"), !Do(Leader, A::Switch, 2) &&
        Do(Partner, A::Defeat, 0, First) && !Do(Partner, A::Switch, 2) && !Do(Leader, A::Switch, 0) &&
        !Do(Leader, A::Switch, 6) && Do(Leader, A::Switch, 2) && !Do(Leader, A::Switch, 3))) return false;
    const auto Resume = S;
    TestTrue(TEXT("中断后不能领取或继承命中，重复中断无效"),
        Do(Partner, A::Leave) && !Do(Leader, A::Claim) && !Do(Leader, A::Leave) && !ActiveExpedition(S, Partner));
    S = Resume;
    if (!TestTrue(TEXT("重连按原机关进度完成，一人只领一份"),
        Do(Partner, A::Switch, 3) && Do(Leader, A::Switch, 4) && S.Prizes.Num() == 2 &&
        !Do(Leader, A::Switch, 4) && !Do(Other, A::Claim) && Do(Leader, A::Claim) && !Do(Leader, A::Claim) &&
        Paid == RescuePay)) return false;
    Hidden = S;
    FilterExpedition(Hidden, Partner.Me);
    TestTrue(TEXT("只公开自己的领取记录"), Hidden.Prizes.Num() == 1 && Hidden.Prize(Partner.Me) &&
        !Hidden.Prize(Partner.Me)->bClaimed && Hidden.Prize(Partner.Me)->EventId == First);
    Leader.bResource = Partner.bResource = false;
    Leader.bHub = Partner.bHub = true;
    const auto Completed = S;
    Leader.Peer = Other.Me;
    TestTrue(TEXT("更换名单不转移旧队员报酬，新队伍中的他人也无法领取"),
        Do(Leader, A::Invite) && Do(Other, A::Accept) && !Do(Other, A::Claim) && S.Prize(Partner.Me));
    S = Completed;
    Leader.Peer = Partner.Me;
    TestTrue(TEXT("奖励保留到本人领取。下一次邀请及超时不重复结算"),
        !Do(Leader, A::Invite) && Do(Partner, A::Claim) && !Do(Partner, A::Claim) && Do(Leader, A::Invite) &&
        S.EventId > First && !AdvanceExpedition(S, S.Deadline - 1) && AdvanceExpedition(S, S.Deadline) &&
        !AdvanceExpedition(S, S.Deadline) && !Do(Partner, A::Accept) && Paid == 2 * RescuePay);
    S = Resume;
    Partner.bHub = false;
    Partner.bResource = true;
    Partner.Now = S.Deadline;
    TestTrue(TEXT("到期当秒拒绝继续，过期写回后回拨不重开"),
        !Do(Partner, A::Switch, 3) && AdvanceExpedition(S, Partner.Now) &&
        !AdvanceExpedition(S, Partner.Now - 1) && !Do(Partner, A::Switch, 3) && !Do(Partner, A::Claim));
    Partner.Now = Leader.Now;
    Partner.bHub = true;
    Partner.bResource = false;
    if (!TestTrue(TEXT("重新组队"), Do(Leader, A::Invite) && Do(Partner, A::Accept))) return false;
    Leader.bHub = false;
    Leader.bResource = true;
    TestTrue(TEXT("相同成员在原星球重新探索仍隔离前一场命中"),
        Do(Leader, A::Locate) && !Do(Leader, A::Defeat, 0, First) &&
        Do(Leader, A::Defeat, 0, S.EventId) && S.Credit == 1 && !S.Lights);
    return true;
}
#endif
