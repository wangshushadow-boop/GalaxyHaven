#include "Galaxy/GHTransitRules.h"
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
