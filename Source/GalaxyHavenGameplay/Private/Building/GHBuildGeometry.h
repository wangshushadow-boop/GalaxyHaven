#pragma once

#include "Building/GHHomeBuilding.h"

// 尺寸同时决定网络姿态和端点网格。运行时可调的选位容差使用 Tuning(World)。
namespace GH::Building::Geometry
{
    inline constexpr double Half = Wall::OriginalWidth / 2;
    inline constexpr double Inset = 16.;
    inline constexpr double Seat = Half - Inset;
    inline constexpr double WallSeat = Half - Wall::Thickness / 2;
    inline constexpr double WallHeight = Wall::CellHeight * Wall::OriginalRows;
    inline constexpr double BeamHeight = 30.;
    inline constexpr double PostHeight = WallHeight + BeamHeight;
    inline constexpr double PlateThickness = 26.;
    inline constexpr double Storey = PostHeight + PlateThickness;
    inline constexpr double FenceHalf = 150.;
    inline constexpr double FenceWidth = 24.;
    inline constexpr double FenceHeight = 200.;
    inline constexpr double DecorHalf = 25.;
    inline constexpr double Entry = -96.;
    inline constexpr double Landing = 64.;
    inline constexpr double Exit = Half - 2 * Inset;
    inline constexpr double RunWidth = 108.;
    inline constexpr int32 Steps = 8;

    // 在地基局部坐标中按四分之一圈旋转，避免三角函数误差打破等距关系。
    inline FVector Turn(FVector Local, int32 Turns)
    {
        for (int32 I = 0; I < Turns % 4; ++I) Local = FVector(-Local.Y, Local.X, Local.Z);
        return Local;
    }

    // 槽号 0–3 保留四角编号，4–7 对应同方向的边中点。
    inline FVector Pin(int32 Slot) { return Turn(FVector(Seat,Slot < 4 ? Seat : 0.,0.),Slot); }

    // 整墙沿外边贴齐，角柱与相邻墙的端部共用接缝。
    inline FVector WallPin(int32 Slot) { return Turn(FVector(WallSeat,0,0),Slot); }

    // 整板、开口板和屋顶互斥。自由件用居中坐标加偏置，局部 X、Y 各保留九位。
    inline uint64 SlotKey(int32 FloorId, uint8 Level, EPart Kind, int32 Slot, FIntPoint Offset)
    {
        if (IsDeck(Kind)) Kind = EPart::Roof;
        const uint64 Position = Kind == EPart::Decor ?
            (uint64(Offset.X + int32(Half)) << 9) | uint64(Offset.Y + int32(Half)) : uint64(Slot);
        return (uint64(FloorId) << 32) | (uint64(Level) << 31) | (uint64(Kind) << 24) | Position;
    }

    bool BlastHits(const FPiece& Part, FVector Center, double Radius);
    bool AllowsSeam(const FPiece& A, const FPiece& B, double InsetCm);
    bool MatchesFoot(const FPiece& Post, const FPiece& Base, bool bGenerate);
    bool FitsDecor(FIntPoint Offset, uint8 Rotation, EPart BaseKind, uint8 BaseRotation);
    bool OnSurface(const FPiece& Item, const FPiece& Base);
}
