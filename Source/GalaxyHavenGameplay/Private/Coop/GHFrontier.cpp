#include "Coop/GHFrontier.h"
#include "Galaxy/GalaxyMap.h"
#include <gametools/combat/strike.hpp>

bool FGHOrbitalShip::CanOrder(GH::Coop::EFrontier Action) const
{
    using A = GH::Coop::EFrontier;
    if (Order || !Hull) return false;
    switch (Action)
    {
    case A::Left: return Sector > 0;
    case A::Right: return Sector < 2 * FGHFrontier::Center;
    case A::Fire: return true;
    case A::Shield: return Previous != uint8(A::Shield);
    default: return false;
    }
}

bool FGHFrontier::HasValidTarget() const
{
    return Phase == EGHFrontierPhase::Open ? Target.IsEmpty() :
        Target.Equals(UTF8_TO_TCHAR(GH::Galaxy::FrontierId), ESearchCase::CaseSensitive);
}

bool FGHFrontier::Valid() const
{
    using A = GH::Coop::EFrontier;
    using P = EGHFrontierPhase;
    using R = EGHFrontierResult;
    if (!HasValidTarget()) return false;
    if (Prizes.Num() > PrizeLimit - ((Phase == P::Matching || Phase == P::Duel) ? 2 : 0)) return false;
    TSet<FString> Unpaid;
    for (const auto& Prize : Prizes)
    {
        if (Prize.Pilot.IsEmpty() || Unpaid.Contains(Prize.Pilot) ||
            (Prize.Coins != Stake && Prize.Coins != 2 * Stake)) return false;
        if ((Phase == P::Recovery || Phase == P::Occupied) &&
            (Prize.Pilot == North.Pilot || Prize.Pilot == South.Pilot) &&
            (Winner.IsEmpty() ? Prize.Coins != Stake : Winner != Prize.Pilot || Prize.Coins != 2 * Stake)) return false;
        Unpaid.Add(Prize.Pilot);
    }
    const auto Sound = [](FGHOrbitalShip Ship)
    {
        const uint8 Order = Ship.Order;
        Ship.Order = 0;
        return Ship.Sector >= 0 && Ship.Sector <= 2 * Center && Ship.Hull >= 0 && Ship.Hull <= Ship.MaxHull &&
            Ship.Control >= 0 && Ship.Control <= ControlGoal && (!Order || Ship.CanOrder(A(Order))) &&
            (!Ship.Previous || (Ship.Previous >= uint8(A::Left) && Ship.Previous <= uint8(A::Shield)));
    };
    if (!Sound(North) || !Sound(South) || Phase > P::Recovery || Result > R::Interrupted ||
        (Phase == P::Open ? Until != 0 : Until <= 0 || Until > MAX_int64 - 2 * MatchSeconds)) return false;
    if (Phase == P::Open || Phase == P::Matching)
    {
        if (Round || !Winner.IsEmpty() || Result != R::None) return false;
        for (const auto* Ship : {&North, &South})
            if (Ship->Hull != Ship->MaxHull || Ship->Control || Ship->Previous || Ship->Order) return false;
        if (Phase == P::Open) return North.Pilot.IsEmpty() && South.Pilot.IsEmpty();
        return !North.Pilot.IsEmpty() && !South.Pilot.IsEmpty() && North.Pilot != South.Pilot &&
            !Unpaid.Contains(North.Pilot) && North.Sector == 1 && South.Sector == 2 * Center - 1;
    }
    if (North.Pilot.IsEmpty() || South.Pilot.IsEmpty() || North.Pilot == South.Pilot ||
        Round < 1 || Round > RoundLimit) return false;
    if (Phase == P::Duel)
        return !Unpaid.Contains(North.Pilot) && !Unpaid.Contains(South.Pilot) && Winner.IsEmpty() &&
            Result == R::None && North.Hull && South.Hull && North.Control < ControlGoal && South.Control < ControlGoal &&
            !(North.Order && South.Order);
    return !North.Order && !South.Order && Result != R::None &&
        (Winner.IsEmpty() ? Phase == P::Recovery && (Result == R::Draw || Result == R::Interrupted) :
            (Winner == North.Pilot || Winner == South.Pilot) && Result < R::Draw);
}

namespace GH::Coop
{
    // 退回押金或分配奖池只发生在离开候战、对战状态的瞬间。换人、恢复都不清除未领奖金。
    static void ResetZone(FGHFrontier& Zone)
    {
        auto Prizes = MoveTemp(Zone.Prizes);
        Zone = {};
        Zone.Prizes = MoveTemp(Prizes);
    }

    static void CancelMatch(FGHFrontier& Zone)
    {
        Zone.Prizes.Add(FGHFrontierPrize{Zone.North.Pilot, Zone.Stake});
        ResetZone(Zone);
    }

    static void Finish(FGHFrontier& Zone, int64 At, EGHFrontierResult Result, const FString& Victor)
    {
        using P = EGHFrontierPhase;
        Zone.Result = Result;
        Zone.North.Order = Zone.South.Order = 0;
        Zone.Winner = Victor;
        if (Victor.IsEmpty())
        {
            Zone.Prizes.Add(FGHFrontierPrize{Zone.North.Pilot, Zone.Stake});
            Zone.Prizes.Add(FGHFrontierPrize{Zone.South.Pilot, Zone.Stake});
            Zone.Phase = P::Recovery;
            Zone.Until = At + Zone.RecoverySeconds;
        }
        else
        {
            Zone.Prizes.Add(FGHFrontierPrize{Victor, 2 * Zone.Stake});
            Zone.Phase = P::Occupied;
            Zone.Until = At + Zone.OccupationSeconds;
        }
    }

    static void ResolveRound(FGHFrontier& Zone, int64 Now)
    {
        using A = EFrontier;
        using R = EGHFrontierResult;
        auto& N = Zone.North;
        auto& S = Zone.South;
        for (auto* Ship : {&N, &S})
        {
            if (Ship->Order == uint8(A::Left)) --Ship->Sector;
            if (Ship->Order == uint8(A::Right)) ++Ship->Sector;
        }

        // 双方先位移，再按同一距离齐射。被击毁的一方本轮已锁定的炮击仍然有效。
        if (FMath::Abs(N.Sector - S.Sector) <= FGHOrbitalShip::Range)
        {
            const auto Fire = [](const FGHOrbitalShip& Attacker, FGHOrbitalShip& Target)
            {
                if (Attacker.Order != uint8(A::Fire)) return;
                using namespace gametools::combat;
                const int32 Boost = Attacker.Previous == uint8(A::Shield) ? Attacker.Boost : 0;
                const DamagePart Cannon[]{{Attacker.Power + Boost}};
                const int32 Shield = Target.Order == uint8(A::Shield) ? Target.Power : 0;
                Target.Hull = resolve_strike({Cannon}, {Target.Hull, Shield}).after.hp;
            };
            Fire(N, S);
            Fire(S, N);
        }
        for (auto* Ship : {&N, &S})
        {
            Ship->Previous = Ship->Order;
            Ship->Order = 0;
        }
        if (N.Sector == Zone.Center && S.Sector != Zone.Center) ++N.Control;
        if (S.Sector == Zone.Center && N.Sector != Zone.Center) ++S.Control;
        if (!N.Hull || !S.Hull)
        {
            if (!N.Hull && !S.Hull) return Finish(Zone, Now, R::Draw, {});
            return Finish(Zone, Now, R::Destroyed, N.Hull ? N.Pilot : S.Pilot);
        }
        if (N.Control == Zone.ControlGoal || S.Control == Zone.ControlGoal)
            return Finish(Zone, Now, R::Capture, N.Control == Zone.ControlGoal ? N.Pilot : S.Pilot);
        if (Zone.Round == Zone.RoundLimit)
        {
            const int32 Score = N.Control == S.Control ? N.Hull - S.Hull : N.Control - S.Control;
            if (!Score) return Finish(Zone, Now, R::Draw, {});
            return Finish(Zone, Now, R::Score, Score > 0 ? N.Pilot : S.Pilot);
        }
        ++Zone.Round;
        Zone.Until = Now + Zone.TurnSeconds;
    }

    bool AdvanceFrontier(FGHFrontier& Zone, int64 Now)
    {
        using P = EGHFrontierPhase;
        using R = EGHFrontierResult;
        if (!Zone.Until || Now < Zone.Until || !Zone.HasValidTarget()) return false;
        // 使用原截止时间补算，长时间离线可以一次跨过占领和复原两个阶段。
        if (Zone.Phase == P::Matching) CancelMatch(Zone);
        if (Zone.Phase == P::Duel)
        {
            if (!Zone.North.Order && !Zone.South.Order) Finish(Zone, Zone.Until, R::Interrupted, {});
            else Finish(Zone, Zone.Until, R::Timeout, Zone.North.Order ? Zone.North.Pilot : Zone.South.Pilot);
        }
        if (Zone.Phase == P::Occupied && Now >= Zone.Until)
        {
            Zone.Phase = P::Recovery;
            Zone.Until += Zone.RecoverySeconds;
        }
        if (Zone.Phase == P::Recovery && Now >= Zone.Until) ResetZone(Zone);
        return true;
    }

    void InterruptFrontier(FGHFrontier& Zone, int64 Observed, int64 Now)
    {
        // 只按上次已确认的时间裁决超时。没有到期凭据的对战按中断退押金。
        AdvanceFrontier(Zone, Observed);
        if (Zone.Phase == EGHFrontierPhase::Duel)
            Finish(Zone, Now, EGHFrontierResult::Interrupted, {});
        else if (Zone.Phase == EGHFrontierPhase::Matching) CancelMatch(Zone);
        else ResetZone(Zone); // 保留已结算的奖金，结束无法确认剩余时长的占领或复原。
    }

    FString ApplyFrontier(FGHFrontier& Zone, const FContext& C, FEffect& Effect)
    {
        using A = EFrontier;
        using P = EGHFrontierPhase;
        if (!C.bHub || C.Me.IsEmpty()) return TEXT("边境战术区仅在主星服务站开放。");
        if (!C.bFrontier || !Zone.HasValidTarget()) return TEXT("当前星图无可用的边境争夺目标。");
        if (C.Now <= 0 || C.Now > MAX_int64 - 3 * Zone.MatchSeconds || (Zone.Until && C.Now >= Zone.Until))
            return TEXT("战区状态已变化，请刷新。");
        const A Action = A(C.Action);
        const int32 Prize = Zone.Prizes.IndexOfByPredicate([&](const auto& Due){ return Due.Pilot == C.Me; });
        if (Action == A::Claim)
        {
            if (Prize == INDEX_NONE) return TEXT("当前没有可领的押金或奖励。");
            Effect.Coins = Zone.Prizes[Prize].Coins;
            Zone.Prizes.RemoveAtSwap(Prize);
            return {};
        }
        auto& N = Zone.North;
        auto& S = Zone.South;
        if (Action == A::Join)
        {
            if (!C.bShip) return TEXT("请先在主星星港购买飞船。");
            if (C.Peer.IsEmpty() || C.Me == C.Peer) return TEXT("本次银河没有可用对手。");
            if (Prize != INDEX_NONE) return TEXT("请先领取本人的押金或奖励。");
            if (Zone.Phase == P::Open)
            {
                if (Zone.Prizes.Num() > Zone.PrizeLimit - 2) return TEXT("未结奖池已满，请先结清往期押金。");
                // 候战也锁定双方角色。换名单重启后，新角色不能替原对手接受邀战。
                Zone.Target = UTF8_TO_TCHAR(Galaxy::FrontierId);
                N.Pilot = C.Me;
                N.Sector = 1;
                S.Pilot = C.Peer;
                S.Sector = 2 * Zone.Center - 1;
                Zone.Phase = P::Matching;
                Zone.Until = C.Now + Zone.MatchSeconds;
            }
            else if (Zone.Phase == P::Matching && S.Pilot == C.Me && N.Pilot == C.Peer)
            {
                Zone.Phase = P::Duel;
                Zone.Round = 1;
                Zone.Until = C.Now + Zone.TurnSeconds;
            }
            else return TEXT("报名已结束，或对手不在当前名单。");
            Effect.Coins = -Zone.Stake;
            return {};
        }
        const bool bParticipant = N.Pilot == C.Me || S.Pilot == C.Me;
        if (Zone.Phase == P::Matching && bParticipant && Action == A::Withdraw)
        {
            CancelMatch(Zone);
            return {};
        }
        if (Zone.Phase != P::Duel || !bParticipant)
            return TEXT("当前没有你参与的对战。");
        if (Action == A::Withdraw)
        {
            Finish(Zone, C.Now, EGHFrontierResult::Surrender, N.Pilot == C.Me ? S.Pilot : N.Pilot);
            return {};
        }
        auto& Ship = N.Pilot == C.Me ? N : S;
        if (!Ship.CanOrder(Action)) return TEXT("已锁定指令，或当前无法执行此战术。");
        Ship.Order = C.Action;
        if (N.Order && S.Order) ResolveRound(Zone, C.Now);
        return {};
    }

    void FilterFrontier(FGHFrontier& Zone, const FString& Me)
    {
        Zone.Prizes.RemoveAll([&](const auto& Prize){ return Prize.Pilot != Me; });
        if (Zone.North.Pilot != Me && Zone.South.Pilot != Me)
        {
            Zone.North = {};
            Zone.South = {};
            Zone.Winner.Reset();
            Zone.Round = 0;
            Zone.Result = EGHFrontierResult::None;
        }
        else
        {
            if (Zone.North.Pilot != Me) Zone.North.Order = 0;
            if (Zone.South.Pilot != Me) Zone.South.Order = 0;
        }
    }
}
