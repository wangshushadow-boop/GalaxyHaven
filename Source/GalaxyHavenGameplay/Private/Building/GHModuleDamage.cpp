#include "Building/GHModuleDamage.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHPartShape.h"

namespace GH::Building
{
    EPlacement PlanModuleRepair(const FPiece& Target, FPiece* Repaired, FConstructionCost& Quote, const UWorld* World)
    {
        if (!Target.Fixed() || Target.Id <= 0) return EPlacement::Stale;
        if (Target.Kind != EPart::Module || !Target.ValidGeometry() ||
            Target.ModuleDamage < 0 || Target.ModuleDamage >= Block::MaxHP(Target.Spec.Material,World))
            return EPlacement::Invalid;
        if (!Target.ModuleDamage) return EPlacement::Undamaged;
        // 修复消耗一件同材质的最短方材。
        FConstructionCost Cost;
        FGHPartSpec Unit;
        Unit.Material = Target.Spec.Material;
        Unit.Shape = EGHShape::Cube;
        if (!Cost.AddModule(Unit) || !Cost.HasCharge()) return EPlacement::Invalid;
        if (Repaired)
        {
            *Repaired = Target;
            Repaired->ModuleDamage = 0;
        }
        Quote = Cost;
        return EPlacement::Ready;
    }

    EPlacement PlanModuleHit(const FPiece& Target, int32 Power, FPiece& Damaged, const UWorld* World)
    {
        if (!Target.Fixed() || Target.Id <= 0) return EPlacement::Stale;
        if (Target.Kind != EPart::Module || !Module::ValidSpec(Target.Spec) || Target.ModuleDamage < 0)
            return EPlacement::Invalid;
        const int32 Maximum = Block::MaxHP(Target.Spec.Material,World);
        const int32 Health = Block::RemainingHP(Target.Spec.Material,Maximum-Target.ModuleDamage,Power,World);
        if (Health < 0) return EPlacement::Invalid;
        Damaged = Target;
        if (Health) Damaged.ModuleDamage = Maximum-Health;
        else Damaged.bRemoved = true;
        return EPlacement::Ready;
    }
}
