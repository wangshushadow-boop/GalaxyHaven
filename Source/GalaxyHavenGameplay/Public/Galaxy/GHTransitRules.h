#pragma once

namespace GH::Transit
{
    inline constexpr int Hold = 64;
    inline constexpr int GateCapacity = 16;
    inline constexpr int Batch = 8;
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

        constexpr bool Valid() const { return Capacity > 0; }
    };

    // 同一货舱按八件一批。班船可分批托运，最后一批抵达才交接整票。
    constexpr int Batches(int Quantity) { return (Quantity + Batch - 1) / Batch; }
    constexpr FQuote ShuttleQuote(int Quantity)
    {
        return Quantity >= 0 && Quantity <= Hold ? FQuote{Batch, 0, 6 * Batches(Quantity)} : FQuote{};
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
