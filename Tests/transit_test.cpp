#include "Galaxy/GHTransitRules.h"
#include "Galaxy/GHLandingDeadline.h"
#include <climits>
#include <initializer_list>
#include <gametools/economy/trade.hpp>

using namespace GH::Transit;
using namespace gametools::economy;

static_assert(ShuttleQuote(0).Valid() && !ShuttleQuote(0).Coins && !ShuttleQuote(0).Seconds);
static_assert(!ShuttleQuote(0, 0).Valid() && !ShuttleQuote(1, 3).Valid());
static_assert(ShuttleQuote(INT_MAX).Seconds == 60 && ShuttleQuote(INT_MAX, 2).Seconds == 120);
static_assert(ShuttleQuote(Hold + 1).Seconds == 54 && !ShuttleQuote(Hold + 1).Coins);
static_assert(!FreightQuote(0, 1).Valid() && !FreightQuote(1, 3).Valid() && !ShipQuote(1, 0).Valid());
static_assert(GateQuote(16).Valid() && !GateQuote(17).Valid());
static_assert(ShipQuote(8, 1).Fuel < ShipQuote(9, 1).Fuel && ShipQuote(Hold, 2).Fuel <= Tank);

static_assert([] {
    FLandingDeadline landing{100.};
    // 航票到期前的客户端上报不能延长交接。交接后另起计时，过期回执不能复活连接。
    landing.Progress(99., 1, true);
    if (landing.TimedOut(99.) || !landing.TimedOut(100.)) return false;
    FLandingDeadline paid{100.};
    paid.Commit(99.);
    if (paid.TimedOut(100.)) return false;
    paid.Progress(159., 1, false);
    paid.Progress(160., 0, true);
    if (!paid.TimedOut(159.)) return false;
    // 回执先于截止时间，轮询稍晚。只按收件时刻续时，重复页和后续施工不续时。
    FLandingDeadline slow{};
    slow.Commit(0.);
    slow.Progress(59.99, 1, false);
    if (slow.TimedOut(60.01) || !slow.TimedOut(59.99 + TransferSeconds)) return false;
    slow.Progress(118., 2, false);
    auto stalled = slow;
    stalled.Progress(177., 2, false);
    if (!stalled.TimedOut(178.)) return false;
    slow.Progress(177., 0, true);
    if (slow.TimedOut(178.01)) return false;
    slow.Progress(235., 3, false);
    slow.Progress(236., 0, true);
    return slow.TimedOut(237.);
}());

int main()
{
    for (const int count : {INT_MIN, -1, Hold + 1, INT_MAX})
        if (ShuttleQuote(count).Valid() != (count >= 0) || ShipQuote(count, 1).Valid() ||
            GateQuote(count).Valid() || FreightQuote(count, 1).Valid()) return 1;

    for (int count = 1; count <= Hold; ++count)
    {
        const auto shuttle = ShuttleQuote(count);
        const auto transfer = ShuttleQuote(count, 2);
        if (shuttle.bViaHub || !transfer.bViaHub || transfer.Seconds != 2 * shuttle.Seconds ||
            transfer.Capacity != shuttle.Capacity || transfer.Coins || transfer.Fuel) return 7;
        const auto ship = ShipQuote(count, 1);
        const auto gate = GateQuote(count);
        const auto delivery = FreightQuote(count, 1);
        if (shuttle.Coins || shuttle.Fuel || shuttle.Seconds != 6 * ((count - 1) / shuttle.Capacity + 1) ||
            ship.Capacity < count || ship.Seconds >= shuttle.Seconds || ship.Fuel <= 0 ||
            ShipQuote(count, 2).Fuel != ship.Fuel * 2) return 2;
        if (gate.Valid() != (count <= GateCapacity) || (gate.Valid() &&
            (gate.Seconds >= ship.Seconds || gate.Coins <= 0 || gate.Capacity < count))) return 3;
        if (delivery.Capacity < count || delivery.Coins <= 0 || delivery.Seconds != 30 ||
            FreightQuote(count, 2).Coins != delivery.Coins + 2 || FreightQuote(count, 2).Seconds != 60) return 4;
        for (int fee : {gate.Coins, delivery.Coins, ship.Fuel})
        {
            if (fee && plan_balance(fee - 1, -fee).status != TradeStatus::InsufficientFunds) return 5;
            const auto paid = plan_balance(fee, -fee);
            if (paid.status != TradeStatus::Success || paid.balance_after != 0) return 6;
        }
    }
}
