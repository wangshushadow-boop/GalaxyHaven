#pragma once

#include "Building/GHHomeBuilding.h"
#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"

namespace GH::Building::Geometry
{
    // 顶板、开口板和屋面共用一个安装位。墙片沿用原槽，装饰按完整有符号偏移区分。
    struct FSlotKey
    {
        int32 FloorId;
        int32 Level;
        EPart Kind;
        FIntPoint Position;
        int32 Z = 0;
        uint8 Rotation = 0;

        bool operator==(const FSlotKey&) const = default;

        bool operator<(const FSlotKey& B) const
        {
            if (FloorId != B.FloorId) return FloorId < B.FloorId;
            if (Level != B.Level) return Level < B.Level;
            if (Kind != B.Kind) return Kind < B.Kind;
            if (Position.X != B.Position.X) return Position.X < B.Position.X;
            if (Position.Y != B.Position.Y) return Position.Y < B.Position.Y;
            if (Z != B.Z) return Z < B.Z;
            return Rotation < B.Rotation;
        }

        friend uint32 GetTypeHash(const FSlotKey& Key)
        {
            const uint32 XY = HashCombineFast(uint32(Key.Position.X), uint32(Key.Position.Y));
            const uint32 Location = HashCombineFast(XY, uint32(Key.Z));
            return HashCombineFast(HashCombineFast(uint32(Key.FloorId), uint32(Key.Level)),
                HashCombineFast(HashCombineFast(uint32(Key.Kind), uint32(Key.Rotation)), Location));
        }
    };

    inline FSlotKey SlotKey(int32 FloorId, int32 Level, EPart Kind, int32 Slot, FIntPoint Offset,
        int32 LinkId = 0, FIntVector LocalCm = FIntVector::ZeroValue, uint8 Rotation = 0)
    {
        if (Kind == EPart::Module)
            return {FloorId, 0, Kind, FIntPoint(LocalCm.X, LocalCm.Y), LocalCm.Z, Rotation};
        if (Kind == EPart::Deck && LinkId > 0)
            return {FloorId, Level, EPart::Roof, FIntPoint(Slot, 1)};
        return {FloorId, Level, IsDeck(Kind) ? EPart::Roof : Kind,
            Kind == EPart::Decor ? Offset : FIntPoint(Slot, 0)};
    }

    inline FSlotKey SlotKey(const FPiece& P)
    {
        return SlotKey(P.FloorId, P.Level, P.Kind, P.Slot, P.Offset, P.LinkId, P.LocalCm, P.Rotation);
    }

    // 本次 B1/B3/B4 查询内的紧凑编号。编号与遍历顺序无关，原键保留供诊断。
    class FSlotTable
    {
    public:
        void Add(const FSlotKey& Key) { Keys.Add(Key); }
        void Seal()
        {
            Keys.Sort();
            Keys.SetNum(Algo::Unique(Keys), EAllowShrinking::No);
        }
        uint64 Id(const FSlotKey& Key) const
        {
            const int32 Index = Algo::BinarySearch(Keys, Key);
            check(Index != INDEX_NONE);
            return uint64(Index + 1);
        }
        const FSlotKey& KeyFor(uint64 Id) const
        {
            check(Id > 0 && Id <= uint64(Keys.Num()));
            return Keys[int32(Id - 1)];
        }

    private:
        TArray<FSlotKey, TInlineAllocator<16>> Keys;
    };

    // 位置只在局部整数厘米中量化。基准的旋转和星球坐标始终保留双精度。
    inline bool LocalCentimeters(const FTransform& Frame, FVector World, FIntVector& Out)
    {
        const FVector Local = Frame.InverseTransformPosition(World);
        if (Local.ContainsNaN() || Local.GetMin() < MIN_int32 || Local.GetMax() > MAX_int32) return false;
        Out = FIntVector(FMath::RoundToInt(Local.X), FMath::RoundToInt(Local.Y), FMath::RoundToInt(Local.Z));
        return true;
    }
}
