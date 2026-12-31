#pragma once

namespace GH::Transit
{
    inline constexpr int Hold = 64;
    inline constexpr int GateCapacity = 16;
    inline constexpr int Batch = 8;
    inline constexpr int ShuttleBatchSeconds = 6;
    inline constexpr int MaxShuttleBatches = 10;
    inline constexpr int Tank = 100;
    inline constexpr int ShipPrice = 120;
    inline constexpr int InitialFuel = 20;
    inline constexpr int GatePrice = 60;
    inline constexpr int GateMetal = 4;
    inline constexpr int GatePlank = 8;

    struct FQuote
    {
        int Capacity = 0;
        int Coins = 0;
        int Seconds = 0;
        int Fuel = 0;
        bool bViaHub = false;

        constexpr bool Valid() const { return Capacity > 0; }
    };

    // 全部随身货物合并分批。公共航班不设总量门槛，每段等待封顶，避免重载玩家滞留。
    constexpr int Batches(int Quantity) { return Quantity / Batch + (Quantity % Batch != 0); }
    constexpr FQuote ShuttleQuote(int Quantity, int Legs = 1)
    {
        if (Quantity < 0 || (Legs != 1 && Legs != 2)) return {};
        const int Count = Batches(Quantity);
        const int PerLeg = ShuttleBatchSeconds * (Count < MaxShuttleBatches ? Count : MaxShuttleBatches);
        return {Batch, 0, PerLeg * Legs, 0, Legs == 2};
    }
    constexpr FQuote ShipQuote(int Quantity, int Legs)
    {
        return Quantity >= 0 && Quantity <= Hold && (Legs == 1 || Legs == 2) ?
            FQuote{Hold, 0, 1 + 2 * Legs, (2 + Batches(Quantity)) * Legs} : FQuote{};
    }
    constexpr FQuote GateQuote(int Quantity)
    {
        return Quantity >= 0 && Quantity <= GateCapacity ? FQuote{GateCapacity, 2, 1} : FQuote{};
    }
    constexpr FQuote FreightQuote(int Quantity, int Legs)
    {
        return Quantity > 0 && Quantity <= Hold && (Legs == 1 || Legs == 2) ?
            FQuote{Hold, 2 * Legs + Batches(Quantity), 30 * Legs} : FQuote{};
    }
}
