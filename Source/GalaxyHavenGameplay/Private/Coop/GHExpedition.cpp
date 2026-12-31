#include "Coop/GHExpedition.h"

namespace GH::Coop
{
    constexpr int32 PrizeLimit = 64;
    constexpr uint8 AllLit = (1 << LampCount) - 1;

    static uint8 Toggle(int32 Index)
    {
        return (1 << Index) | (1 << ((Index + 1) % LampCount)) | (1 << ((Index + LampCount - 1) % LampCount));
    }

    // 从全亮状态反向执行三次不同操作，保证有解且必须双方参与。
    static uint8 Ruin(int64 EventId)
    {
        const int32 First = int32(EventId % LampCount);
        const int32 Last = (First + 2 + int32(EventId / LampCount % 2)) % LampCount;
        return AllLit ^ Toggle(First) ^ Toggle((First + 1) % LampCount) ^ Toggle(Last);
    }

    static void Close(FGHExpedition& S)
    {
        S.Deadline = 0;
        S.Captain.Reset();
        S.Partner.Reset();
        S.Planet.Reset();
        S.bAccepted = S.bPartnerTurn = false;
        S.Credit = S.Lights = 0;
    }

    bool AdvanceExpedition(FGHExpedition& S, int64 Now)
    {
        if (!S.Deadline || Now < S.Deadline) return false;
        Close(S);
        return true;
    }

    void FilterExpedition(FGHExpedition& S, const FString& Me)
    {
        S.Prizes.RemoveAll([&](const auto& Award){ return Award.Player != Me; });
        if (!S.Seat(Me))
        {
            const int64 BusyUntil = S.Deadline;
            Close(S);
            S.EventId = 0;
            S.Deadline = BusyUntil;
        }
    }

    int64 ActiveExpedition(const FGHExpedition& S, const FContext& C)
    {
        const uint8 Seat = S.Seat(C.Me);
        return Seat && !(S.Credit & Seat) && S.bAccepted && C.bResource && !S.Planet.IsEmpty() &&
            S.Planet == C.Planet && C.Now < S.Deadline ? S.EventId : 0;
    }

    void FRescueCredit::Add(const FGHExpedition& S, const FContext& C, int64 HitEvent)
    {
        if (!HitEvent || HitEvent != ActiveExpedition(S, C)) return;
        if (EventId != HitEvent) *this = {HitEvent, 0};
        Seats |= S.Seat(C.Me);
    }

    bool FRescueCredit::Apply(FGHExpedition& S, int64 Now) const
    {
        if (!EventId || S.EventId != EventId || !S.bAccepted || S.Planet.IsEmpty() || Now >= S.Deadline ||
            Seats > BothRescuers || !(Seats & ~S.Credit)) return false;
        S.Credit |= Seats;
        if (S.Credit == BothRescuers) S.Lights = Ruin(S.EventId);
        return true;
    }

    FString ApplyExpedition(FGHExpedition& S, const FContext& C, FEffect& Effect)
    {
        using A = EExpedition;
        const auto Action = A(C.Action);
        if (C.Me.IsEmpty() || C.Now <= 0 || C.Now > MAX_int64 - RescueMinutes * 60 ||
            (!C.bHub && !C.bResource)) return TEXT("请到公共星球参与救援。");
        if (Action == A::Claim)
        {
            auto* Award = S.Prizes.FindByPredicate([&](const auto& P){ return P.Player == C.Me; });
            if (!Award || Award->bClaimed) return TEXT("没有待领的救援报酬。");
            Award->bClaimed = true;
            Effect.Coins = RescuePay;
            return {};
        }
        if (Action == A::Invite)
        {
            if (S.Deadline || !C.bHub || C.Peer.IsEmpty() || C.Peer == C.Me || S.EventId == MAX_int64)
                return TEXT("请在主星邀请同伴，一次只能开启一项救援。");
            int32 Pending = 0;
            for (const auto& Award : S.Prizes)
            {
                if (Award.bClaimed) continue;
                if (Award.Player == C.Me || Award.Player == C.Peer) return TEXT("双方请先领取上次救援的报酬。");
                ++Pending;
            }
            if (Pending > PrizeLimit - 2) return TEXT("待领名额已满，请先结清救援报酬。");
            S.Prizes.RemoveAll([](const auto& P){ return P.bClaimed; });
            ++S.EventId;
            S.Captain = C.Me;
            S.Partner = C.Peer;
            S.Deadline = C.Now + 180;
            return {};
        }

        const uint8 Seat = S.Seat(C.Me);
        if (!Seat || C.Now >= S.Deadline) return TEXT("你不在这支队伍中，或本次救援已结束。");
        if (Action == A::Leave)
        {
            Close(S);
            return {};
        }
        if (Action == A::Accept && Seat == 2 && C.bHub && !S.bAccepted)
        {
            S.bAccepted = true;
            S.Deadline = C.Now + RescueMinutes * 60;
            return {};
        }
        if (!S.bAccepted || !C.bResource || C.Planet.IsEmpty()) return TEXT("组队后请前往资源星。");
        if (Action == A::Locate && Seat == 1 && S.Planet.IsEmpty())
        {
            S.Planet = C.Planet;
            return {};
        }
        if (S.Planet != C.Planet) return TEXT("请到本次救援所在的资源星。");
        if (Action != A::Switch || S.Credit != BothRescuers || S.bPartnerTurn != (Seat == 2) ||
            C.Quantity < 1 || C.Quantity > LampCount) return TEXT("当前不能操作该机关。");
        S.Lights ^= Toggle(C.Quantity - 1);
        S.bPartnerTurn = !S.bPartnerTurn;
        if (S.Lights == AllLit)
        {
            S.Prizes.Add(FGHRescuePrize{S.Captain, S.EventId});
            S.Prizes.Add(FGHRescuePrize{S.Partner, S.EventId});
            Close(S);
        }
        return {};
    }
}

uint8 FGHExpedition::Seat(const FString& Player) const
{
    return Player.IsEmpty() ? 0 : Player == Captain ? 1 : Player == Partner ? 2 : 0;
}

const FGHRescuePrize* FGHExpedition::Prize(const FString& Player) const
{
    return Prizes.FindByPredicate([&](const auto& P){ return P.Player == Player; });
}

bool FGHExpedition::Valid() const
{
    using namespace GH::Coop;
    if (EventId < 0 || Deadline < 0 || Prizes.Num() > PrizeLimit - (Deadline ? 2 : 0)) return false;
    TSet<FString> Seen;
    for (const auto& Award : Prizes)
    {
        if (Award.Player.IsEmpty() || Seen.Contains(Award.Player) || Award.EventId <= 0 || Award.EventId > EventId ||
            (Deadline && (Award.EventId == EventId || Seat(Award.Player)))) return false;
        Seen.Add(Award.Player);
    }
    if (Deadline)
    {
        if (!EventId || Captain.IsEmpty() || Partner.IsEmpty() || Captain == Partner) return false;
    }
    else if (!Captain.IsEmpty() || !Partner.IsEmpty() || bAccepted) return false;
    if ((!bAccepted && !Planet.IsEmpty()) || (Planet.IsEmpty() && Credit) || Credit > BothRescuers) return false;
    return Credit == BothRescuers ? Lights < AllLit : !Lights && !bPartnerTurn;
}
