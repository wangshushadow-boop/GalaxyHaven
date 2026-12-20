#pragma once

#include "CoreMinimal.h"
#include "GHWallSurface.generated.h"

// 编号同时用于蓝图高四位和 M_GHWallSurface 的纹理选择。只在末尾追加，保留 0 兼容原石墙。
UENUM()
enum class EGHWallSurface : uint8
{
    Stone = 0,
    RedBrick = 1,
    IronBrick = 2,
    Timber = 3,
    Earth = 4,
    TimberFrame = 5,
    Slate = 6,
    Copper = 7,
    Steel = 8,
    Mosaic = 9,
    Gabion = 10,
    Wood = 11, // 未加固木墙和门框的物理参数，不参与加固墙面选择
    Count UMETA(Hidden)
};
static_assert(uint8(EGHWallSurface::Count) <= 16);

// 仅记录尚未击穿的格子，按格号递增。未受损的墙无需分配。
USTRUCT()
struct FGHWallDamage
{
    GENERATED_BODY()
    UPROPERTY() uint16 Cell = 0;
    UPROPERTY() uint16 Damage = 0;
    bool operator==(const FGHWallDamage&) const = default;
};

namespace GH::Building
{
    inline constexpr int32 WallBlastPower = 100;

    struct FWallMaterial
    {
        int32 MassKg, CapacityKN, MaxHP, BlastReduction;
    };

    GALAXYHAVENGAMEPLAY_API const FWallMaterial& WallMaterial(EGHWallSurface Surface);

    inline bool ValidSurface(EGHWallSurface Surface, bool bStone)
    {
        return bStone ? Surface < EGHWallSurface::Count && Surface != EGHWallSurface::Wood
                      : Surface == EGHWallSurface::Stone;
    }
}
