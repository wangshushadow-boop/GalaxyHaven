#pragma once

#include "Building/GHConstruction.h"

namespace GH::Building
{
    // 每次只修一件受到的材料损伤，不恢复断边、钻孔或已移除的实例。
    EPlacement PlanModuleRepair(const FPiece& Target, FPiece* Repaired, FConstructionCost& Quote,
        const UWorld* World = nullptr);
    EPlacement PlanModuleHit(const FPiece& Target, int32 Power, FPiece& Damaged, const UWorld* World = nullptr);
    FBox ShellBounds(const FPiece& Target, FVector Point, double Radius);
    bool ModuleInShell(const FPiece& Part, const FPiece& Target, FVector Point, double Radius);
}
