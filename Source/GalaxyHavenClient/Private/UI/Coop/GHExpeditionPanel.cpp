#include "UI/Coop/GHCoopPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Coop
{
    using namespace UIStyle;

    static void RuinPanel(FPanel& P, const FGHExpedition& S, bool bMyTurn)
    {
        P.Line(TEXT("遗迹救援舱   ·   五灯联锁"), Cyan);
        P.Line(TEXT("两人轮流操作。每次翻转选中的灯和左右两邻灯，第 1 与第 5 灯相邻。全部点亮即可打开救援舱。"));
        P.Line(bMyTurn ? TEXT("轮到你选择一盏灯") : TEXT("等待同伴操作"), Gold);
        const auto Lamps = SNew(SHorizontalBox);
        const auto Controls = SNew(SHorizontalBox);
        for (int32 I = 0; I < LampCount; ++I)
        {
            const bool bLit = (S.Lights & (1 << I)) != 0;
            Lamps->AddSlot().FillWidth(1).Padding(3)
            [
                SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(bLit ? Cyan : Ink).Padding(0,12).HAlign(HAlign_Center)
                [
                    MakeCaption(FText::FromString(FString::Printf(TEXT("%d    %s"), I + 1,
                        bLit ? TEXT("已亮") : TEXT("熄灭"))),14,bLit ? Ink : Muted)
                ]
            ];
            if (bMyTurn) Controls->AddSlot().FillWidth(1).Padding(3)
                [P.MakeButton(FString::Printf(TEXT("翻转 %d"), I + 1), EExpedition::Switch, INDEX_NONE, I + 1)];
        }
        P.Body->AddSlot().AutoHeight().Padding(0,6)[Lamps];
        if (bMyTurn) P.Body->AddSlot().AutoHeight()[Controls];
    }

    void ExpeditionPanel(FPanel& P, const FGHExpedition& S)
    {
        using A = EExpedition;
        const auto& C = P.C;
        P.Line(FString::Printf(TEXT("失联的勘探队   ·   双人救援   ·   %d 分钟   ·   每人 %d 星币"),
            RescueMinutes, RescuePay), Cyan);
        const auto* Award = S.Prize(C.Me);
        if (Award)
        {
            P.Line(FString::Printf(TEXT("救援 #%lld 成功    %s"), Award->EventId,
                Award->bClaimed ? TEXT("报酬已领取") : TEXT("队员已脱险，报酬可在任一公共服务站领取")), Gold);
            if (!Award->bClaimed) P.Button(TEXT("领取救援报酬"), A::Claim);
        }
        if (!S.Deadline)
        {
            P.Line(TEXT("在主星组队，队长前往资源星锁定求救信号。两人击退野兽后，在当地服务站接入专属遗迹并解救勘探队。"));
            if (!C.bHub) P.Line(TEXT("请回主星服务站发起新救援。"), Muted);
            else if (C.Peer.IsEmpty()) P.Line(TEXT("本次银河未配置同行角色。"), Muted);
            else if (!Award || Award->bClaimed) P.Button(TEXT("邀请 ") + C.Peer + TEXT(" 组队救援"), A::Invite);
            return;
        }
        const uint8 Seat = S.Seat(C.Me);
        if (!Seat)
        {
            P.Countdown(TEXT("另一支救援队正在行动"), S.Deadline);
            return;
        }
        P.Line(FString::Printf(TEXT("救援 #%lld    队长 %s    队员 %s"), S.EventId, *S.Captain, *S.Partner));
        P.Countdown(S.bAccepted ? TEXT("救援剩余") : TEXT("邀请剩余"), S.Deadline);
        if (!S.bAccepted)
        {
            if (Seat == 2 && C.bHub) P.Button(TEXT("接受邀请并开始倒计时"), A::Accept);
            else P.Line(TEXT("等待队员在主星服务站确认邀请。"));
            P.Button(Seat == 1 ? TEXT("撤销邀请") : TEXT("拒绝邀请"), A::Leave);
            return;
        }
        if (S.Planet.IsEmpty())
        {
            P.Line(TEXT("队长可在任一资源星服务站接通求救信号，锁定后两人需在同一星球完成救援。"));
            if (Seat == 1 && C.bResource) P.Button(TEXT("接通 ") + C.Planet + TEXT(" 求救信号"), A::Locate);
        }
        else
        {
            P.Line(FString::Printf(TEXT("目标星 %s    队长 %s    队员 %s"), *S.Planet,
                S.Credit & 1 ? TEXT("已参战") : TEXT("未参战"), S.Credit & 2 ? TEXT("已参战") : TEXT("未参战")), Gold);
            if (C.Planet != S.Planet) P.Line(TEXT("请从星港前往 ") + S.Planet + TEXT(" 会合。"));
            else if (S.Credit != BothRescuers)
                P.Line(TEXT("到保护区外，各参与击败一只野兽，可围攻同一只。倒地前须直接命中并在附近存活，完成后返回本站。"));
            else RuinPanel(P, S, S.bPartnerTurn == (Seat == 2));
        }
        P.Line(TEXT("断线后可在期限内继续。离队、超时或计时无法恢复时，双方本次救援结束，已获战利品保留。"), Muted);
        P.Button(TEXT("离队并中止救援"), A::Leave);
    }
}
