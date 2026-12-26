#include "Building/GHModuleDamage.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    // 小方块按中心距离计算。其他形状按真实受击点裁剪剩余实体，洞内空隙不参与。
    bool ModuleInShell(const FPiece& Part, const FPiece& Target, FVector Point, double Radius)
    {
        if (!Part.Fixed() || Part.Kind != EPart::Module || !Target.Fixed() || Target.Kind != EPart::Module ||
            !FMath::IsFinite(Radius) || Radius < 0. || Point.ContainsNaN()) return false;
        const double Limit = Radius*Radius+1.e-6;
        if (Part.Spec.Shape == EGHShape::Cube && Target.Spec.Shape == EGHShape::Cube)
            return FVector::DistSquared(Part.Pose().GetLocation(),Target.Pose().GetLocation()) <= Limit;
        const FVector Local = Part.Pose().InverseTransformPosition(Point);
        if (FBox::BuildAABB(FVector::ZeroVector,Part.Extent()).ComputeSquaredDistanceToPoint(Local) > Limit)
            return false;
        for (const auto& Box : Part.CollisionBoxes())
            if (FBox::BuildAABB(Box.Center,Box.Extent).ComputeSquaredDistanceToPoint(Local) <= Limit)
                return true;
        return false;
    }

    EPlacement PlanModuleRepair(const FPiece& Target, FPiece& Repaired, FConstructionCost& Quote, const UWorld* World)
    {
        if (!Target.Fixed() || Target.Id <= 0) return EPlacement::Stale;
        if (Target.Kind != EPart::Module || !Module::ValidSpec(Target.Spec) || !Target.Drill.Valid() ||
            Target.ModuleDamage < 0 || Target.ModuleDamage >= Block::MaxHP(Target.Spec.Material,World))
            return EPlacement::Invalid;
        if (!Target.ModuleDamage) return EPlacement::Undamaged;
        // 修复消耗一件同材质的最短方材。
        FConstructionCost Cost;
        FGHPartSpec Unit;
        Unit.Material = Target.Spec.Material;
        Unit.Shape = EGHShape::Cube;
        if (!Cost.AddModule(Unit) || !Cost.HasCharge()) return EPlacement::Invalid;
        Repaired = Target;
        Repaired.ModuleDamage = 0;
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
