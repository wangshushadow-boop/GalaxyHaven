#include "Coop/GHFrontier.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFrontierTest, "GalaxyHaven.Server.Frontier",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFrontierTest::RunTest(const FString&)
{
    using namespace GH::Coop;
    using A = EFrontier;
    using P = EGHFrontierPhase;
    using R = EGHFrontierResult;
    const FString One = TEXT("one"), Two = TEXT("two"), Other = TEXT("other");
    FGHFrontier Zone;
    Zone.Prizes.Add(FGHFrontierPrize{One, Zone.Stake});
    Zone.Prizes.Add(FGHFrontierPrize{One, 2 * Zone.Stake});
    TestFalse(TEXT("同一角色不能同时持有押金和奖池奖励"), Zone.Valid());
    Zone = {};
    FContext C;
    C.Now = 100;
    int64 Balance = 0;
    const auto Send = [&](const FString& Who, A Action)
    {
        C.Me = Who;
        C.Peer = Who == One ? Two : One;
        C.Action = uint8(Action);
        FEffect Change;
        if (!ApplyFrontier(Zone, C, Change).IsEmpty()) return false;
        Balance += Change.Coins;
        return Zone.Valid();
    };
    const auto Pair = [&]{ return Send(One, A::Join) && Send(Two, A::Join) && Zone.Phase == P::Duel; };
    const auto Play = [&](A First, A Second){ return Send(One, First) && Send(Two, Second); };
    const auto Advance = [&](int64 To)
    {
        C.Now = To;
        return AdvanceFrontier(Zone, To) && Zone.Valid();
    };
    C.bShip = true;
    TestFalse(TEXT("不能在家园或资源星参战"), Send(One, A::Join));
    C.bShip = false;
    C.bHub = true;
    TestFalse(TEXT("无船不能登记"), Send(One, A::Join));
    C.bShip = true;
    TestFalse(TEXT("战区必须存在于本次星图"), Send(One, A::Join));
    C.bFrontier = true;
    if (!TestTrue(TEXT("候战只冻结一笔押金，可撤销且不可重复领回"),
        Send(One, A::Join) && !Send(Other, A::Join) && !Send(One, A::Join) && Balance == -Zone.Stake &&
        Send(One, A::Withdraw) && !Send(Two, A::Claim) && !Send(One, A::Join) &&
        Send(One, A::Claim) && !Balance && !Send(One, A::Claim))) return false;
    if (!TestTrue(TEXT("仅被邀者可以拒绝邀战，押金归还邀战者"),
        Send(One, A::Join) && !Send(Other, A::Withdraw) && Send(Two, A::Withdraw) &&
        !Send(Two, A::Claim) && Send(One, A::Claim) && !Balance)) return false;
    if (!TestTrue(TEXT("候战可保留到截止前一秒"), Send(One, A::Join) &&
        !AdvanceFrontier(Zone, Zone.Until - 1))) return false;
    C.Now = Zone.Until;
    if (!TestTrue(TEXT("截止当秒不可参战，超时后按角色退回押金"),
        !Send(Two, A::Join) && AdvanceFrontier(Zone, C.Now) && !AdvanceFrontier(Zone, C.Now) &&
        Send(One, A::Claim) && !Balance)) return false;

    if (!TestTrue(TEXT("只接受两名参战者的当轮单次密令"),
        Pair() && !Send(Other, A::Withdraw) && !Send(Other, A::Fire) &&
        Send(One, A::Right) && !Send(One, A::Shield))) return false;
    TestTrue(TEXT("首道密令写库不作废对手同时发出的指令"), Zone.RoundRevision(17) == 16);
    if (!TestTrue(TEXT("专服报名固定绑定 F1"), Zone.Target == TEXT("F1"))) return false;
    for (const auto* OtherTarget : {TEXT("C"), TEXT("H2"), TEXT("A1"), TEXT("f1")})
    {
        auto Changed = Zone;
        Changed.Target = OtherTarget;
        TestFalse(TEXT("公共星和家园不能替换战区"), Changed.Valid());
    }
    auto Viewer = Zone;
    FilterFrontier(Viewer, Two);
    TestTrue(TEXT("对方下令前不泄露密令"), !Viewer.North.Order && Zone.North.Order == uint8(A::Right));
    FilterFrontier(Viewer, Other);
    TestTrue(TEXT("局外人不可查看身份或战况"), Viewer.North.Pilot.IsEmpty() && Viewer.South.Pilot.IsEmpty());
    Viewer = Zone;
    FilterFrontier(Viewer, One);
    TestTrue(TEXT("重连仍能看到已锁定密令"), Viewer.North.Order == uint8(A::Right));
    Viewer.North.Sector = -1;
    TestFalse(TEXT("拒绝越界战区存档"), Viewer.Valid());
    const auto Duel = Zone;
    if (!TestTrue(TEXT("恢复后先移动再交火，开盾可抵伤和蓄能，不能连开"),
        Send(Two, A::Left) && Play(A::Shield, A::Fire) && Zone.North.Hull == 6 &&
        !Send(One, A::Shield) && Play(A::Fire, A::Fire) && Zone.South.Hull == 1 && Zone.North.Hull == 3)) return false;
    TestTrue(TEXT("普通回合不重发星图"), Duel.SameChartAs(Zone));
    if (!TestTrue(TEXT("同轮互毁按平局退回，双方分别领取"),
        Play(A::Fire, A::Fire) && Zone.Result == R::Draw && Zone.Phase == P::Recovery && !Duel.SameChartAs(Zone) &&
        Send(One, A::Claim) && Send(Two, A::Claim) && !Balance && Advance(Zone.Until))) return false;

    if (!TestTrue(TEXT("独占中继站可获胜，非本人不可领取"),
        Pair() && Play(A::Right, A::Right) && Play(A::Right, A::Shield) && Play(A::Fire, A::Fire) &&
        Play(A::Shield, A::Fire) && Zone.Result == R::Capture && Zone.Winner == One &&
        !Send(Two, A::Claim) && !Send(Other, A::Claim))) return false;
    Viewer = Zone;
    FilterFrontier(Viewer, Two);
    TestTrue(TEXT("对手看不到奖池凭据"), Viewer.Prizes.IsEmpty());
    TestTrue(TEXT("奖池变化不影响星图"), Zone.SameChartAs(Viewer));
    Viewer.Winner = Two;
    TestFalse(TEXT("占领者变化必须更新星图"), Zone.SameChartAs(Viewer));
    const int64 End = Zone.Until;
    if (!TestTrue(TEXT("复原不回滚占领结果，未领取的奖金按身份保留"),
        Advance(End) && Zone.Phase == P::Recovery && !AdvanceFrontier(Zone, End - 1) &&
        Advance(End + Zone.RecoverySeconds) && Zone.Phase == P::Open && Zone.Target.IsEmpty() && Send(One, A::Claim) && !Balance)) return false;
    if (!TestTrue(TEXT("退出只结算一次，战区跨服重启补算后开放"),
        Pair() && Send(One, A::Withdraw) && !Send(One, A::Withdraw) && Zone.Winner == Two &&
        Advance(Zone.Until + Zone.RecoverySeconds) && Send(Two, A::Claim) && !Balance)) return false;
    if (!TestTrue(TEXT("单方超时判负且旧命令失效"), Pair() && Send(Two, A::Fire))) return false;
    C.Now = Zone.Until;
    if (!TestTrue(TEXT("到期拒绝新密令，补算按原截止时刻"),
        !Send(One, A::Right) && Advance(C.Now + 600) && Zone.Phase == P::Open &&
        Send(Two, A::Claim) && !Balance)) return false;
    if (!TestTrue(TEXT("双方中断时全额保留待领押金"),
        Pair() && Advance(Zone.Until) && Zone.Result == R::Interrupted &&
        Send(One, A::Claim) && Send(Two, A::Claim) && !Balance && Advance(Zone.Until))) return false;
    if (!TestTrue(TEXT("击毁优先于敌方控制，胜者领取全部押金"),
        Pair() && Play(A::Right, A::Left) && Play(A::Fire, A::Left) && Play(A::Fire, A::Fire) &&
        Zone.Result == R::Destroyed && Zone.Winner == One && Zone.South.Control > Zone.North.Control &&
        Advance(Zone.Until + Zone.RecoverySeconds) && Send(One, A::Claim) && !Balance)) return false;
    if (!TestTrue(TEXT("限时计分准备"), Pair() && Play(A::Right, A::Left) &&
        Play(A::Right, A::Fire) && Play(A::Left, A::Right))) return false;
    for (int32 I = 3; I < Zone.RoundLimit; ++I)
        if (!TestTrue(TEXT("射程外齐射"), Play(A::Fire, A::Fire))) return false;
    return TestTrue(TEXT("限时计分先比控制再比舰体"),
        Zone.Result == R::Score && Zone.Winner == One && Zone.North.Hull < Zone.South.Hull &&
        Send(One, A::Claim) && !Balance);
}
#endif
