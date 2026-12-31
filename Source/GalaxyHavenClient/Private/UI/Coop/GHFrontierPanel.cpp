#include "UI/Coop/GHCoopPanel.h"
#include "UI/GHUIDrawing.h"
#include "Widgets/SLeafWidget.h"

namespace GH::Coop
{
    // 只绘制双方都已看到的上轮结果。每个节点表示一格，金色双环是 F1 中继站。
    class SOrbitBoard final : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SOrbitBoard) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, const FGHOrbitalShip& Own, const FGHOrbitalShip& Other)
        {
            Mine = Own;
            Rival = Other;
        }

        FVector2D ComputeDesiredSize(float) const override { return FVector2D(320, 138); }
        int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
            int32 Layer, const FWidgetStyle&, bool) const override
        {
            using namespace UIStyle;
            const FVector2f Size(G.GetLocalSize());
            const FVector2f Center = Size * .5f;
            const float Step = Size.X / float(FGHFrontier::Center * 2 + 1);
            const auto Line = [&](int32 Depth, TArray<FVector2f> Points, FLinearColor Tint, float Width)
            {
                FSlateDrawElement::MakeLines(Out, Layer + Depth, G.ToPaintGeometry(), MoveTemp(Points),
                    ESlateDrawEffect::None, Tint, true, Width);
            };
            FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"),
                ESlateDrawEffect::None, Ink);
            Line(1, UI::RingPoints(Center, 22, 48), Gold, 1.6f);
            Line(1, UI::RingPoints(Center, 16, 36), Gold.CopyWithNewOpacity(.6f), 3.f);
            const auto Lane = [&](float Y, const FGHOrbitalShip& Ship, const FGHOrbitalShip& Enemy, FLinearColor Color)
            {
                const FVector2f From((Ship.Sector + .5f) * Step, Y);
                const FVector2f To((Enemy.Sector + .5f) * Step, Size.Y - Y);
                const float Sign = From.X <= To.X ? 1.f : -1.f;
                Line(1, {FVector2f(Step * .5f, Y), FVector2f(Size.X - Step * .5f, Y)}, Muted.CopyWithNewOpacity(.5f), 1.f);
                for (int32 I = 0; I <= FGHFrontier::Center * 2; ++I)
                {
                    const bool bSignal = I == FGHFrontier::Center;
                    Line(2, UI::RingPoints({(I + .5f) * Step, Y}, bSignal ? 9.f : 4.f, 20),
                        bSignal ? Gold : Muted, 1.5f);
                }
                if (Ship.Previous == uint8(EFrontier::Fire) && FMath::Abs(Ship.Sector - Enemy.Sector) <= Ship.Range)
                    Line(3, {From, To}, Color.CopyWithNewOpacity(.68f), 2.f);
                if (Ship.Previous == uint8(EFrontier::Shield))
                    Line(3, UI::RingPoints(From, 21, 32), Color, 2.f);
                const FVector2f Nose = From + FVector2f(Sign * 15, 0);
                Line(4, {Nose, From + FVector2f(-Sign * 12, -11), From - FVector2f(Sign * 5, 0),
                    From + FVector2f(-Sign * 12, 11), Nose}, Ship.Hull ? Color : Muted, 3.f);
            };
            Lane(32.f, Mine, Rival, Cyan);
            Lane(Size.Y - 32.f, Rival, Mine, Alert);
            return Layer + 4;
        }

    private:
        FGHOrbitalShip Mine, Rival;
    };

    static const TCHAR* OrderName(uint8 Order)
    {
        switch (EFrontier(Order))
        {
        case EFrontier::Left: return TEXT("左移");
        case EFrontier::Right: return TEXT("右移");
        case EFrontier::Fire: return TEXT("射击");
        case EFrontier::Shield: return TEXT("开盾");
        default: return TEXT("待命");
        }
    }

    static const TCHAR* BattleResult(EGHFrontierResult Result)
    {
        using R = EGHFrontierResult;
        switch (Result)
        {
        case R::Destroyed: return TEXT("舰体击毁");
        case R::Capture: return TEXT("夺取中继站");
        case R::Score: return TEXT("回合计分");
        case R::Surrender: return TEXT("一方撤退");
        case R::Timeout: return TEXT("一方超时");
        case R::Draw: return TEXT("平局");
        case R::Interrupted: return TEXT("对战中断");
        default: return TEXT("");
        }
    }

    void FrontierPanel(FPanel& P, const FGHFrontier& Zone)
    {
        using namespace UIStyle;
        using A = EFrontier;
        using Phase = EGHFrontierPhase;
        const auto& Me = P.C.Me;
        P.Line(TEXT("F1    烽火边境    /    独立轨道战术区"), Gold);
        P.Line(TEXT("关闭服务站后按 M，选择粉色边境星查看战况。金色轨道表示该星已被占领。"), Muted);
        if (!P.C.bHub)
        {
            P.Line(TEXT("请回中央主星服务站参战、续战或领奖。离开后回合仍计时。"));
            return;
        }

        if (!Zone.Prizes.IsEmpty())
            P.Button(FString::Printf(TEXT("领取 %d 星币"), Zone.Prizes[0].Coins), A::Claim);
        if (Zone.Phase == Phase::Open || Zone.Phase == Phase::Matching)
        {
            P.Line(FString::Printf(TEXT("双人自愿参战，每人押 %d 星币。胜者领 %d 星币、控制 F1 共 %d 秒，败者损失押金。"),
                Zone.Stake, 2 * Zone.Stake, Zone.OccupationSeconds));
            P.Line(FString::Printf(TEXT("邀战 %d 秒内有效，双方均可取消。取消、平局、双方超时或计时无法恢复时退还押金。开战后退出或单方超时判负。押金与奖金在此领取。"),
                Zone.MatchSeconds));
            P.Line(FString::Printf(TEXT("应战即开战，每回合 %d 秒，关窗、离站或掉线均不停表，重连可续战。真实飞船、货物、家园及公共星球不受损。"),
                Zone.TurnSeconds), Alert);
            if (Zone.Phase == Phase::Matching) P.Countdown(TEXT("报名截止"), Zone.Until);
            if (Zone.North.Pilot == Me) P.Button(TEXT("撤销报名，押金转至待领"), A::Withdraw);
            else if (P.C.Peer.IsEmpty() || (Zone.Phase == Phase::Matching &&
                (Zone.South.Pilot != Me || Zone.North.Pilot != P.C.Peer)))
                P.Line(TEXT("当前名单中没有可用对手。"));
            else if (!P.C.bShip) P.Line(TEXT("参战需要一艘飞船，请到主星星港购买。"));
            else if (Zone.Prizes.IsEmpty())
                P.Button(FString::Printf(TEXT("同意规则并支付押金    ·    %s %s"),
                    Zone.Phase == Phase::Open ? TEXT("邀战") : TEXT("应战"), *P.C.Peer), A::Join);
            if (Zone.South.Pilot == Me) P.Button(TEXT("拒绝邀战"), A::Withdraw);
        }
        else
        {
            if (Zone.Phase == Phase::Duel)
                P.Countdown(FString::Printf(TEXT("第 %d / %d 回合    ·    下令剩余"), Zone.Round, Zone.RoundLimit), Zone.Until);
            else
            {
                if (Zone.Result != EGHFrontierResult::None)
                    P.Line(FString::Printf(TEXT("%s    ·    %s"), BattleResult(Zone.Result),
                        Zone.Winner.IsEmpty() ? TEXT("各自退还押金") : Zone.Winner == Me ? TEXT("你获胜了") : TEXT("对手获胜")), Gold);
                if (Zone.Phase == Phase::Occupied)
                    P.Countdown(Zone.Winner == Me ? TEXT("你控制着 F1，剩余") : TEXT("F1 被占领，剩余"), Zone.Until);
                else P.Countdown(TEXT("战区复原中"), Zone.Until);
            }
            const bool bNorth = Zone.North.Pilot == Me;
            if (!bNorth && Zone.South.Pilot != Me) return;
            const auto& Own = bNorth ? Zone.North : Zone.South;
            const auto& Other = bNorth ? Zone.South : Zone.North;
            const auto Stats = [&](const TCHAR* Name, const FGHOrbitalShip& Ship, FLinearColor Tint)
            {
                P.Line(FString::Printf(TEXT("%s    %d 区    舰体 %d / %d    控制 %d / %d    上轮 %s"),
                    Name, Ship.Sector + 1, Ship.Hull, Ship.MaxHull, Ship.Control, Zone.ControlGoal, OrderName(Ship.Previous)), Tint);
            };
            Stats(TEXT("我舰"), Own, Cyan);
            P.Body->AddSlot().AutoHeight().Padding(0, 4)[SNew(SOrbitBoard, Own, Other)];
            Stats(*Other.Pilot, Other, Alert);
            if (Zone.Phase != Phase::Duel) return;
            auto Actions = SNew(SHorizontalBox);
            for (const auto Act : {A::Left, A::Right, A::Fire, A::Shield})
            {
                auto Button = P.MakeButton(OrderName(uint8(Act)), Act);
                Button->SetEnabled(Own.CanOrder(Act));
                Actions->AddSlot().FillWidth(1).Padding(2)[Button];
            }
            P.Body->AddSlot().AutoHeight().Padding(0, 5)[Actions];
            if (Own.Order) P.Line(FString::Printf(TEXT("已锁定%s，等待对方下令。"), OrderName(Own.Order)), Cyan);
        }
        P.Line(FString::Printf(TEXT("双方各选一次，先移动再齐射。左右移动一格，间距不超过 %d 格时射击伤害为 %d。护盾抵挡 %d 点，下轮射击额外 +%d，不能连开。"),
            FGHOrbitalShip::Range, FGHOrbitalShip::Power, FGHOrbitalShip::Power, FGHOrbitalShip::Boost), Muted);
        P.Line(FString::Printf(TEXT("独占金色中区每轮获得 1 点控制。击毁优先，双方同毁平局，控制达 %d 点获胜。%d 轮后先比控制再比舰体。"),
            Zone.ControlGoal, Zone.RoundLimit), Muted);
        if (Zone.Phase == Phase::Duel) P.Button(TEXT("退出战区，认负并放弃押金"), A::Withdraw);
    }
}
