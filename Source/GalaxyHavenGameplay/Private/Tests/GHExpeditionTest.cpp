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
    const auto Do = [&](FContext C, A Action, int32 Lamp = 0)
    {
        C.Action = uint8(Action);
        C.Quantity = Lamp;
        FEffect Effect;
        const bool bOk = ApplyExpedition(S, C, Effect).IsEmpty();
        Paid += Effect.Coins;
        TestTrue(TEXT("每次转移后均可读档"), S.Valid());
        return bOk;
    };
    const auto Defeat = [&](const FContext& C, int64 Event)
    {
        FRescueCredit Hit;
        Hit.Add(S, C, Event);
        return Hit.Apply(S, C.Now) && S.Valid();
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
        !ActiveExpedition(S, Partner) && !Defeat(Partner, First) && !Do(Leader, A::Defeat) &&
        !Defeat(Leader, First + 1) && ActiveExpedition(S, Leader) == First)) return false;
    Partner.Planet = Leader.Planet;
    FRescueCredit Pending;
    Pending.Add(S, Leader, First);
    Pending.Add(S, Partner, First + 1);
    TestTrue(TEXT("另一事件的命中不能加入本次合击"), Pending.EventId == First && Pending.Seats == 1);
    Pending.Add(S, Partner, First);
    Pending.Add(S, Leader, First);
    auto Partial = S;
    Partial.Credit = 1;
    TestTrue(TEXT("补写凭据包含已结算席位时只补齐剩余席位"), Pending.Apply(Partial, Leader.Now) &&
        Partial.Credit == BothRescuers && Partial.Valid() && !Pending.Apply(Partial, Leader.Now));
    auto Candidate = S;
    if (!TestTrue(TEXT("同兽双人合击只生成一次完整候选，写入失败无部分贡献"),
        Pending.Seats == BothRescuers && Pending.Apply(Candidate, Leader.Now) && Candidate.Valid() &&
        Candidate.Credit == BothRescuers && !S.Credit && !S.Lights)) return false;
    const uint8 Lights = Candidate.Lights;
    Candidate = S;
    if (!TestTrue(TEXT("合击补写无需重新命中，过期、重复及中断后的重试均无效"),
        !Pending.Apply(Candidate, S.Deadline) && Pending.Apply(Candidate, Leader.Now + 1) &&
        Candidate.Credit == BothRescuers && Candidate.Lights == Lights && !Pending.Apply(Candidate, Leader.Now + 2) &&
        AdvanceExpedition(Candidate, S.Deadline) && !Pending.Apply(Candidate, Leader.Now))) return false;
    if (!TestTrue(TEXT("分别击败只记录本人一次贡献"), Defeat(Leader, First) &&
        !Defeat(Leader, First) && S.Credit == 1)) return false;
    if (!TestTrue(TEXT("双方有效贡献后才能交替解谜"), !Do(Leader, A::Switch, 2) &&
        Defeat(Partner, First) && !Do(Partner, A::Switch, 2) && !Do(Leader, A::Switch, 0) &&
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
    Hidden = S;
    Hidden.Prizes[1].Player = Hidden.Prizes[0].Player;
    TestFalse(TEXT("同一角色的已领、未领凭据不能重复出现"), Hidden.Valid());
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
        Do(Leader, A::Locate) && !Defeat(Leader, First) && !Pending.Apply(S, Leader.Now) &&
        Defeat(Leader, S.EventId) && S.Credit == 1 && !S.Lights);
    return true;
}
#endif
