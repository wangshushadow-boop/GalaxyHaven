#pragma once

#include "CoreMinimal.h"

namespace GH::Building::Block
{
    constexpr uint8 Wood = 1, Stone = 2, Iron = 3, Copper = 4;
    constexpr bool IsSolidMaterial(uint8 Material) { return Material >= Wood && Material <= Copper; }
    enum class ETool : uint8 { None, Repair, Shoot, Shell };
    constexpr bool IsShot(ETool Tool) { return Tool == ETool::Shoot || Tool == ETool::Shell; }
}
